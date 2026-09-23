#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "mechanism_ids.hpp"
#include "mechanism_value.hpp"

namespace dillen::kernel {

struct StaticDefinitionSource
{
    std::string sourceName;
    std::string virtualPath;
    std::uint32_t line = 1;
    std::uint32_t column = 1;
};

struct StaticDefinition
{
    StaticDefinitionId id;
    StaticDefinitionTypeId type;
    std::string canonicalName;
    std::uint32_t schemaVersion = 0;
    std::map<std::string, MechanismValue> fields;
    StaticDefinitionSource source;
};

MechanismReference MakeStaticDefinitionReference(
    StaticDefinitionTypeId type,
    StaticDefinitionId definition
);

}
