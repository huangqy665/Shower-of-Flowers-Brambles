#pragma once

#include "native_source_layout.hpp"
#include "static_definition_composition.hpp"
#include "static_definition_schema.hpp"

namespace dillen::authoring {

struct BoundNativeDefinition
{
    kernel::StaticDefinitionDraft draft;
    parser::SourceSpan sourceSpan;
    std::string replacementOrderSource;
    std::string seriesOrdinalField;
    std::string importedDocumentPath;
};

bool BindNativeDefinitions(
    const parser::NativeSourceDocument& document,
    const kernel::StaticDefinitionSchemaRegistry& schemas,
    std::vector<BoundNativeDefinition>& output,
    parser::DiagnosticBag& diagnostics,
    const std::map<std::string, const parser::NativeSourceDocument*>* documents = nullptr
);

}
