#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mechanism_ids.hpp"
#include "mechanism_value.hpp"

namespace dillen::kernel {

struct StaticDefinitionFieldSchema;

struct StaticDefinitionValueSchema
{
    StaticDefinitionValueSchema();
    StaticDefinitionValueSchema(const StaticDefinitionValueSchema& other);
    StaticDefinitionValueSchema& operator=(
        const StaticDefinitionValueSchema& other
    );
    StaticDefinitionValueSchema(StaticDefinitionValueSchema&& other) noexcept;
    StaticDefinitionValueSchema& operator=(
        StaticDefinitionValueSchema&& other
    ) noexcept;
    ~StaticDefinitionValueSchema();

    MechanismValueKind kind = MechanismValueKind::Null;
    std::optional<double> minimumNumber;
    std::optional<double> maximumNumber;
    std::optional<std::size_t> minimumSize;
    std::optional<std::size_t> maximumSize;
    std::vector<std::string> allowedValues;
    std::optional<StaticDefinitionTypeId> referenceType;
    std::unique_ptr<StaticDefinitionValueSchema> listElement;
    std::vector<StaticDefinitionFieldSchema> objectFields;
};

struct StaticDefinitionFieldSchema
{
    std::string name;
    StaticDefinitionValueSchema value;
    bool required = false;
    std::optional<MechanismValue> defaultValue;
};

struct StaticDefinitionSchema
{
    StaticDefinitionTypeId type;
    std::string canonicalName;
    std::uint32_t version = 0;
    std::vector<StaticDefinitionFieldSchema> fields;
};

enum class StaticDefinitionSchemaRegisterResult
{
    Added,
    InvalidSchema,
    DuplicateVersion,
    TypeCollision,
    Frozen
};

class StaticDefinitionSchemaRegistry
{
public:
    StaticDefinitionSchemaRegisterResult Register(
        StaticDefinitionSchema schema
    );
    void Clear();
    void Freeze();
    bool IsFrozen() const noexcept;
    std::size_t Size() const noexcept;
    const StaticDefinitionSchema* Find(
        StaticDefinitionTypeId type,
        std::uint32_t version
    ) const;
    const StaticDefinitionSchema* Find(
        std::string_view canonicalName,
        std::uint32_t version
    ) const;
    const StaticDefinitionSchema* Latest(
        StaticDefinitionTypeId type
    ) const;
    const std::vector<StaticDefinitionSchema>& All() const noexcept;

private:
    void RebuildIndexes();

    std::vector<StaticDefinitionSchema> schemas_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t>
        indexByVersion_;
    std::map<StaticDefinitionTypeId, std::size_t> latestByType_;
    bool frozen_ = false;
};

bool IsValidStaticDefinitionValueSchema(
    const StaticDefinitionValueSchema& schema
);
bool ValidateAndCompleteStaticDefinitionValue(
    const StaticDefinitionValueSchema& schema,
    MechanismValue& value
);

}
