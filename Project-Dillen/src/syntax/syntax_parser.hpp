#pragma once

#include <string>
#include <string_view>

#include "syntax_document.hpp"

namespace dillen::syntax {

enum class ParseMode
{
    Document,
    TokensOnly
};

ParseResult ParseStructuredText(
    std::string_view source,
    SourceId sourceId = 0,
    ParseMode mode = ParseMode::Document
);

std::string DecodeQuotedString(std::string_view source);

}
