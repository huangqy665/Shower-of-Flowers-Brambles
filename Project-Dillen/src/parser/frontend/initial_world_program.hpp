#pragma once

#include <cstdint>
#include <string>

#include "source_buffer.hpp"

namespace dillen::authoring {

struct InitialWorldProgram
{
    std::string programName;
    std::string entityTypeName;
    std::uint32_t instructionBudget = 0;
    parser::SourceSpan sourceSpan;
    std::uint32_t whileEligibleLimit = 0;
};

struct InitialEntityComponent
{
    std::string sourcePackageName;
    std::string entityTypeName;
    std::string componentName;
    std::uint32_t schemaVersion = 0;
    parser::SourceSpan sourceSpan;
};

}
