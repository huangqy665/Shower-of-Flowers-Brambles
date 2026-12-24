#pragma once

#include <functional>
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

std::vector<Diagnostic> VisitStructuredGroups(
    std::string_view source,
    SourceId sourceId,
    const std::function<void(const Node&)>& consume
);

bool RecoverBlockBoundaries(ParseResult& result);

}
