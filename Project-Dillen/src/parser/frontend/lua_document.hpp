#pragma once

#include "parser_registry.hpp"
#include "template_registry.hpp"

namespace dillen::frontend {

struct LuaDocument
{
    std::string bytecode;
};

bool RegisterLuaFrontend(parser::TemplateRegistry& templates, parser::ParserRegistry& parsers);

}
