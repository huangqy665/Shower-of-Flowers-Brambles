#include "language_document.hpp"

#include <utility>

#include "diagnostic.hpp"
#include "syntax_parser.hpp"

namespace dillen::frontend {

bool ParseLanguageDocument(
    std::shared_ptr<const parser::SourceBuffer> source,
    parser::ParserId parserId,
    parser::DefinitionTypeId declarationType,
    parser::DiagnosticBag& diagnostics,
    parser::ParseArtifact& artifact
)
{
    if (!source)
    {
        diagnostics.Error(
            "frontend.source_missing",
            "SourceBuffer is null"
        );
        return false;
    }
    auto document = std::make_shared<LanguageDocument>();

    document->parserId = parserId;
    document->declarationType = declarationType;
    document->source = std::move(source);

    auto parsed = syntax::ParseStructuredText(
        document->source->Bytes(),
        document->source->Id(),
        syntax::ParseMode::Document
    );

    document->valid = parsed.Succeeded();

    for (const auto& issue : parsed.diagnostics)
    {
        diagnostics.Error(
            issue.code,
            issue.message,
            issue.span
        );
    }

    const bool valid = document->valid;
    document->syntax = std::move(parsed.document);
    artifact.type = kLanguageDocumentType;
    artifact.value = LanguageDocumentPtr(std::move(document));
    return valid;
}

}