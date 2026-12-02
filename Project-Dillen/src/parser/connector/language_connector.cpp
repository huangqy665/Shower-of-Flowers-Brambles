#include "language_connector.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

#include "authoring_parser.hpp"
#include "language_frontend.hpp"

namespace dillen::connector {

namespace {

using namespace dillen::authoring;

using LowerFunction = bool (*)(
    parser::ParserCursor&,
    parser::ParseArtifact&
);

struct Binding
{
    parser::ParserId parserId;
    parser::DefinitionTypeId outputType;
    LowerFunction lower;
};

const Binding bindings[] = {
    {kMechanismTemplateParser,
     kMechanismTemplateDocumentType,
     ParseMechanismTemplate},

    {kAlgorithmDescriptorParser,
     kAlgorithmDescriptorDocumentType,
     ParseAlgorithmDescriptor},

    {kMechanismDefinitionParser,
     kMechanismDefinitionDocumentType,
     ParseMechanismDefinition},

    {kMechanismSpawnParser,
     kMechanismSpawnDocumentType,
     ParseMechanismSpawn},

    {kRulesetParser,
     kRulesetDocumentType,
     ParseRuleset},

    {kComponentSchemaParser,
     kComponentSchemaDocumentType,
     ParseComponentSchema},

    {kEntityDefinitionParser,
     kEntityDefinitionDocumentType,
     ParseEntityDefinition},

    {kRelationSchemaParser,
     kRelationSchemaDocumentType,
     ParseRelationSchema},

    {kRelationDefinitionParser,
     kRelationDefinitionDocumentType,
     ParseRelationDefinition},

    {kEntityTableParser,
     kEntityTableDocumentType,
     ParseEntityTable},

    {kRelationTableParser,
     kRelationTableDocumentType,
     ParseRelationTable},

    {kPresentationAssetParser,
     kPresentationAssetDocumentType,
     ParsePresentationAsset},

    {kSpawnTableParser,
     kSpawnTableDocumentType,
     ParseSpawnTable},

    {kPackageManifestParser,
     kPackageManifestDocumentType,
     ParsePackageManifest},

    {kCapabilityContractParser,
     kCapabilityContractDocumentType,
     ParseCapabilityContract},

    {kStaticDefinitionSchemaParser,
     kStaticDefinitionSchemaDocumentType,
     ParseStaticDefinitionSchema},

    {kStaticDefinitionParser,
     kStaticDefinitionDocumentType,
     ParseStaticDefinition},

    {kStaticDefinitionTableParser,
     kStaticDefinitionTableDocumentType,
     ParseStaticDefinitionTable},
};

}

bool BindLanguageDocument(
    const frontend::LanguageDocumentPtr& document,
    parser::DiagnosticBag& diagnostics,
    parser::ParseArtifact& artifact
)
{
    if (!document || !document->source)
    {
        diagnostics.Error(
            "connector.language_document_missing",
            "A language document with owned source text is required"
        );
        return false;
    }

    const auto binding = std::find_if(
        std::begin(bindings),
        std::end(bindings),
        [&](const Binding& candidate)
        {
            return candidate.parserId == document->parserId
                && candidate.outputType == document->declarationType;
        }
    );

    if (binding == std::end(bindings))
    {
        diagnostics.Error(
            "connector.language_form_unknown",
            "No kernel binding is registered for this language form"
        );
        return false;
    }

    // 指向 AST，但共享整个 LanguageDocument 的所有权。
    // 因此 Cursor 使用期间，AST 和它引用的源文本都会存活。
    std::shared_ptr<const syntax::Document> syntax(
        document,
        &document->syntax
    );

    parser::ParserCursor cursor(
        std::move(syntax),
        diagnostics,
        document->valid
    );

    const auto diagnosticBegin = diagnostics.All().size();
    const auto errors = diagnostics.ErrorCount();

    parser::ParseArtifact bound;
    bound.type = binding->outputType;

    bool accepted = binding->lower(cursor, bound);

    if (accepted && !cursor.AtEnd())
    {
        diagnostics.Error(
            "parser_registry.trailing_tokens",
            "parser returned before consuming the complete source",
            cursor.Peek().span
        );
        accepted = false;
    }

    // 无效语法已经由前端报告，避免重复追加通用失败诊断。
    if (!accepted
        && document->valid
        && diagnostics.All().size() == diagnosticBegin)
    {
        diagnostics.Error(
            "parser_registry.parse_failed",
            "parser rejected "
                + std::string(document->source->VirtualPath())
                + " without a diagnostic"
        );
    }

    if (!accepted || diagnostics.ErrorCount() != errors)
    {
        return false;
    }

    artifact = std::move(bound);
    return true;
}

bool RegisterLanguageConnector(
    parser::TemplateRegistry& templates,
    parser::ParserRegistry& parsers
)
{
    if (!frontend::RegisterLanguageFrontend(templates, parsers))
    {
        return false;
    }

    for (const auto& binding : bindings)
    {
        const auto* registered = parsers.Find(binding.parserId);

        if (!registered || !registered->parseSource)
        {
            return false;
        }

        auto descriptor = *registered;
        auto parse = std::move(descriptor.parseSource);

        descriptor.outputType = binding.outputType;

        descriptor.parseSource =
            [parse = std::move(parse)](
            std::shared_ptr<const parser::SourceBuffer> source,
            parser::DiagnosticBag& diagnostics,
            parser::ParseArtifact& artifact
            )
        {
        parser::ParseArtifact parsed;
        const bool syntaxValid = parse(
        std::move(source),
        diagnostics,
        parsed
        );
        const auto* document =
        parsed.As<frontend::LanguageDocumentPtr>();
        if (!document)
        {
        diagnostics.Error(
            "connector.language_artifact_invalid",
            "The language frontend returned an invalid artifact"
        );

        return false;
    }
    const bool bound = BindLanguageDocument(
        *document,
        diagnostics,
        artifact
    );
    return syntaxValid && bound;
    };

        if (!parsers.Unregister(binding.parserId)
            || !parsers.Register(std::move(descriptor)))
        {
            return false;
        }
    }

    return true;
}

}