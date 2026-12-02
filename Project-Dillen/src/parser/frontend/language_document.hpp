#pragma once

#include <memory>

#include "diagnostic.hpp"
#include "parse_result.hpp"
#include "source_buffer.hpp"
#include "syntax_document.hpp"

namespace dillen::frontend {

// A document type independent of the original core wiring results.
inline constexpr parser::DefinitionTypeId kLanguageDocumentType =
    0x44494C4C454E2100ULL;

struct LanguageDocument
{
    parser::ParserId parserId = 0;
    parser::DefinitionTypeId declarationType = 0;
    std::shared_ptr<const parser::SourceBuffer> source;
    syntax::Document syntax;
    bool valid = false;
};

using LanguageDocumentPtr =
    std::shared_ptr<const LanguageDocument>;

bool ParseLanguageDocument(
    std::shared_ptr<const parser::SourceBuffer> source,
    parser::ParserId parserId,
    parser::DefinitionTypeId declarationType,
    parser::DiagnosticBag& diagnostics,
    parser::ParseArtifact& artifact
);

}