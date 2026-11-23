#pragma once

#include <deque>
#include <string>
#include <string_view>

#include "syntax_parser.hpp"

namespace dillen::parser {

syntax::ParseResult ParseDelimitedSource(std::string_view bytes, syntax::SourceId source,
    char separator, std::string_view endRow, std::deque<std::string>& storage);

}
