#pragma once

#include "resolver.hpp"
#include "definition_registry.hpp"
#include "parser_registry.hpp"
#include "template.hpp"
#include "template_registry.hpp"

namespace dillen::parser::hoi3 {

inline constexpr TemplateId kBuildingDefinitionTemplate =
    0x484F493300001015ULL;
inline constexpr ParserId kBuildingDefinitionParser =
    0x484F493300002015ULL;
inline constexpr DefinitionTypeId kBuildingDefinitionDocumentType =
    0x484F493300003015ULL;
inline constexpr ResolutionPassId kBuildingDefinitionDeclarePass =
    0x484F493300004018ULL;

bool RegisterBuildingDefinitionSlice(
    TemplateRegistry& templates,
    ParserRegistry& parsers,
    Resolver& resolver,
    dillen::compatibility::hoi3::content::DefinitionRegistry& definitions
);

}
