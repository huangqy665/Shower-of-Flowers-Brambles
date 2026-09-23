#include <iostream>
#include <string>

#include "external_document.hpp"

namespace {

dillen::source::SourceSpan Span(
    dillen::source::SourceId source,
    std::size_t begin,
    std::size_t end
)
{
    return {{source, begin, 1, 1}, {source, end, 1, 1}};
}

dillen::external::ExternalDocument MakeExternal()
{
    using namespace dillen;
    const std::string bytes = "unknown_key = legacy_value\n";
    return {
        {
            1,
            source::SourceDocumentKind::External,
            "corpus/fixture.txt",
            "fixture-1",
            source::ComputeSourceContentDigest(bytes),
            static_cast<std::uint64_t>(bytes.size())
        },
        "text/x-dillen-test",
        bytes
    };
}

}

int main()
{
    using namespace dillen;
    const external::ExternalImporterIdentity importerIdentity{
        "dillen.test.generic_importer",
        1,
        source::ComputeSourceContentDigest("generic-importer-v1")
    };
    const external::NormalizedSchemaIdentity schema{
        "dillen.test.generic_normalized",
        1,
        source::ComputeSourceContentDigest("generic-schema-v1")
    };
    external::ExternalImporterDefinition definition;
    definition.identity = importerIdentity;
    definition.acceptedMediaTypes = {"text/x-dillen-test"};
    definition.outputSchema = schema;
    definition.import = [importerIdentity, schema](
        const std::vector<external::ExternalDocument>& inputs,
        external::NormalizedExternalDocument& output,
        source::SourceDiagnosticBag&
    )
    {
        const std::string bytes = "unknown_key = legacy_value\n";
        output.identity = {
            2,
            source::SourceDocumentKind::Normalized,
            "normalized/fixture.dnir",
            "import-1",
            source::ComputeSourceContentDigest(bytes),
            static_cast<std::uint64_t>(bytes.size())
        };
        output.schema = schema;
        output.canonicalBytes = bytes;
        output.nodes = {
            {
                external::NormalizedNodeKind::Symbol,
                Span(2, 14, 26),
                "legacy_value",
                {},
                {}
            },
            {
                external::NormalizedNodeKind::Object,
                Span(2, 0, bytes.size()),
                {},
                {},
                {{
                    "unknown_key",
                    Span(2, 0, 11),
                    external::NormalizedRelation::Assign,
                    0,
                    Span(2, 0, 26)
                }}
            }
        };
        output.root = 1;
        output.sourceMap.RegisterDocument(inputs.front().identity);
        output.sourceMap.RegisterDocument(output.identity);
        if (output.sourceMap.Add({
                Span(2, 0, bytes.size()),
                {{
                    Span(1, 0, inputs.front().bytes.size()),
                    "source"
                }},
                {
                    importerIdentity.canonicalName,
                    importerIdentity.version,
                    importerIdentity.implementationDigest
                }
            }) != source::SourceMapAddResult::Added)
        {
            return false;
        }
        std::string message;
        return external::SealNormalizedExternalDocument(output, message);
    };

    external::ExternalImporterRegistry registry;
    if (registry.Register(std::move(definition))
            != external::ExternalImporterRegisterResult::Added)
    {
        std::cerr << "External Importer registration failed\n";
        return 1;
    }
    registry.Freeze();

    external::NormalizedExternalDocument output;
    source::SourceDiagnosticBag diagnostics;
    const std::vector<external::ExternalDocument> corpusDocuments = {
        MakeExternal()
    };
    const external::ExternalCorpusIdentity corpus{
        "dillen.test.generic_corpus",
        "fixture-1",
        external::ComputeExternalCorpusDigest(corpusDocuments)
    };
    const external::ExternalImportReport report = registry.Import(
        importerIdentity.canonicalName,
        importerIdentity.version,
        corpus,
        corpusDocuments,
        output,
        diagnostics
    );
    const std::vector<source::SourceTrace> traces =
        output.sourceMap.TraceToRoots(output.nodes[output.root].span);
    if (!report
        || diagnostics.HasErrors()
        || output.nodes.size() != 2
        || output.nodes[output.root].members.size() != 1
        || output.nodes[output.root].members.front().key != "unknown_key"
        || traces.size() != 1
        || traces.front().back().span.begin.source != 1)
    {
        std::cerr << "External Import pipeline failed: "
                  << report.message << '\n';
        return 2;
    }

    external::NormalizedExternalDocument authoredRoot = output;
    authoredRoot.sourceMap = {};
    source::SourceDocumentIdentity authored = MakeExternal().identity;
    authored.kind = source::SourceDocumentKind::Authored;
    authoredRoot.sourceMap.RegisterDocument(authored);
    authoredRoot.sourceMap.RegisterDocument(authoredRoot.identity);
    authoredRoot.sourceMap.Add({
        Span(2, 0, authoredRoot.canonicalBytes.size()),
        {{Span(1, 0, authored.byteSize), "source"}},
        {
            importerIdentity.canonicalName,
            importerIdentity.version,
            importerIdentity.implementationDigest
        }
    });
    std::string provenanceMessage;
    if (external::ValidateNormalizedExternalDocument(
            authoredRoot,
            provenanceMessage))
    {
        std::cerr << "Normalized output without an External root was accepted\n";
        return 3;
    }

    external::ExternalDocument tampered = MakeExternal();
    tampered.bytes += "tamper";
    if (registry.Import(
            importerIdentity.canonicalName,
            importerIdentity.version,
            corpus,
            {std::move(tampered)},
            output,
            diagnostics).status != external::ExternalImportStatus::InvalidInput)
    {
        std::cerr << "Tampered External Document was accepted\n";
        return 4;
    }

    std::cout << "Generic External Document import: passed\n";
    return 0;
}
