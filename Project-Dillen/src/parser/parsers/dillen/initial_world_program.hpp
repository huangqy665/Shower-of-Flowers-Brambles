#pragma once

#include <cstdint>
#include <string>

#include "diagnostic.hpp"

namespace dillen::authoring {

struct InitialWorldProgram
{
    std::string programName;
    std::string entityTypeName;
    std::uint32_t instructionBudget = 0;
    parser::SourceSpan sourceSpan;
};

}
