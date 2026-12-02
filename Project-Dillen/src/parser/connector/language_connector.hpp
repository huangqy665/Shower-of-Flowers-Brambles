#pragma once

#include "diagnostic.hpp"
#include "language_document.hpp"
#include "parse_result.hpp"
#include "parser_registry.hpp"
#include "template_registry.hpp"

namespace dillen::connector {

bool BindLanguageDocument(
    const frontend::LanguageDocumentPtr& document,
    parser::DiagnosticBag& diagnostics,
    parser::ParseArtifact& artifact
);

bool RegisterLanguageConnector(
    parser::TemplateRegistry& templates,
    parser::ParserRegistry& parsers
);

}