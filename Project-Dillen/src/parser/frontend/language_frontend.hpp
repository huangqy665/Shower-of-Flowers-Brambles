#pragma once

#include "language_document.hpp"
#include "parser_registry.hpp"
#include "template_registry.hpp"

namespace dillen::frontend {

bool RegisterLanguageFrontend(
    parser::TemplateRegistry& templates,
    parser::ParserRegistry& parsers
);

}