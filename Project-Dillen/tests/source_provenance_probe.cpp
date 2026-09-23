#include <iostream>
#include <string>

#include "source_provenance.hpp"

namespace {

dillen::source::SourceSpan Span(
    dillen::source::SourceId source,
    std::size_t begin,
    std::size_t end,
    std::uint32_t line
)
{
    return {
        {source, begin, line, 1},
        {source, end, line, static_cast<std::uint32_t>(end - begin + 1)}
    };
}

dillen::source::SourceDocumentIdentity Document(
    dillen::source::SourceId id,
    dillen::source::SourceDocumentKind kind,
    std::string path,
    std::string_view bytes
)
{
    return {
        id,
        kind,
        std::move(path),
        "fixture-1",
        dillen::source::ComputeSourceContentDigest(bytes),
        static_cast<std::uint64_t>(bytes.size())
    };
}

}

int main()
{
    using namespace dillen::source;

    constexpr std::string_view externalBytes = "owner = legacy\n";
    constexpr std::string_view normalizedBytes = "owner: legacy\n";
    constexpr std::string_view generatedBytes = "owner = legacy_owner\n";
    SourceMap map;
    if (map.RegisterDocument(Document(
            1,
            SourceDocumentKind::External,
            "corpus/country.txt",
            externalBytes)) != SourceDocumentRegisterResult::Added
        || map.RegisterDocument(Document(
            2,
            SourceDocumentKind::Normalized,
            "normalized/country.dnir",
            normalizedBytes)) != SourceDocumentRegisterResult::Added
        || map.RegisterDocument(Document(
            3,
            SourceDocumentKind::Generated,
            "generated/country.ddefinition",
            generatedBytes)) != SourceDocumentRegisterResult::Added)
    {
        std::cerr << "source document registration failed\n";
        return 1;
    }

    const SourceTransformIdentity importer{
        "dillen.test.importer",
        1,
        ComputeSourceContentDigest("importer-v1")
    };
    const SourceTransformIdentity mapping{
        "dillen.test.mapping",
        1,
        ComputeSourceContentDigest("mapping-v1")
    };
    if (map.Add({
            Span(2, 0, normalizedBytes.size(), 1),
            {{Span(1, 0, externalBytes.size(), 1), "source"}},
            importer
        }) != SourceMapAddResult::Added
        || map.Add({
            Span(3, 0, generatedBytes.size(), 1),
            {{Span(2, 0, normalizedBytes.size(), 1), "normalized"}},
            mapping
        }) != SourceMapAddResult::Added)
    {
        std::cerr << "source mapping registration failed\n";
        return 2;
    }

    std::string message;
    const std::vector<SourceTrace> traces = map.TraceToRoots(
        Span(3, 0, generatedBytes.size(), 1)
    );
    if (!map.Validate(message)
        || traces.size() != 1
        || traces.front().size() != 3
        || traces.front()[0].span.begin.source != 3
        || traces.front()[0].transform != "dillen.test.mapping"
        || traces.front()[1].span.begin.source != 2
        || traces.front()[1].transform != "dillen.test.importer"
        || traces.front()[2].span.begin.source != 1
        || !traces.front()[2].transform.empty())
    {
        std::cerr << "source provenance trace failed: " << message << '\n';
        return 3;
    }

    SourceMap cyclic;
    cyclic.RegisterDocument(Document(
        1,
        SourceDocumentKind::External,
        "a.txt",
        "a"
    ));
    cyclic.RegisterDocument(Document(
        2,
        SourceDocumentKind::Generated,
        "b.txt",
        "b"
    ));
    if (cyclic.Add({Span(2, 0, 1, 1), {{Span(1, 0, 1, 1), "a"}}, mapping})
            != SourceMapAddResult::Added
        || cyclic.Add({Span(1, 0, 1, 1), {{Span(2, 0, 1, 1), "b"}}, mapping})
            != SourceMapAddResult::Cycle)
    {
        std::cerr << "source provenance cycle was accepted\n";
        return 4;
    }

    SourceMap workspace;
    workspace.RegisterDocument(Document(
        3,
        SourceDocumentKind::Authored,
        "authored/existing.ddefinition",
        "existing"));
    std::vector<std::pair<SourceId, SourceId>> remapped;
    if (workspace.MergeFrom(map, remapped, message)
            != SourceMapMergeResult::Merged
        || remapped.size() != 3
        || remapped.back() != std::make_pair(SourceId{3}, SourceId{4})
        || !workspace.CoversDocument(4))
    {
        std::cerr << "source provenance merge/remap failed: " << message
                  << '\n';
        return 5;
    }
    const std::vector<SourceTrace> remappedTrace = workspace.TraceToRoots(
        Span(4, 0, generatedBytes.size(), 1));
    if (remappedTrace.size() != 1
        || remappedTrace.front().size() != 3
        || remappedTrace.front().back().span.begin.source != 1)
    {
        std::cerr << "remapped provenance no longer reaches its root\n";
        return 6;
    }

    std::string firstDigest;
    if (!ComputeSourceMapDigest(map, firstDigest, message))
    {
        std::cerr << "source map digest failed: " << message << '\n';
        return 7;
    }
    SourceMap renumbered;
    renumbered.RegisterDocument(Document(
        31, SourceDocumentKind::Generated,
        "generated/country.ddefinition", generatedBytes));
    renumbered.RegisterDocument(Document(
        11, SourceDocumentKind::External,
        "corpus/country.txt", externalBytes));
    renumbered.RegisterDocument(Document(
        21, SourceDocumentKind::Normalized,
        "normalized/country.dnir", normalizedBytes));
    if (renumbered.Add({
            Span(21, 0, normalizedBytes.size(), 1),
            {{Span(11, 0, externalBytes.size(), 1), "source"}},
            importer
        }) != SourceMapAddResult::Added
        || renumbered.Add({
            Span(31, 0, generatedBytes.size(), 1),
            {{Span(21, 0, normalizedBytes.size(), 1), "normalized"}},
            mapping
        }) != SourceMapAddResult::Added)
    {
        std::cerr << "renumbered source map construction failed\n";
        return 8;
    }
    std::string renumberedDigest;
    if (!ComputeSourceMapDigest(renumbered, renumberedDigest, message)
        || firstDigest != renumberedDigest)
    {
        std::cerr << "source map digest depends on transient SourceId values\n";
        return 9;
    }
    renumbered.ReplaceTransformForOutputDocument(
        31,
        {"dillen.test.mapping", 2, ComputeSourceContentDigest("mapping-v2")});
    std::string changedDigest;
    if (!ComputeSourceMapDigest(renumbered, changedDigest, message)
        || changedDigest == firstDigest)
    {
        std::cerr << "source map digest ignores transform identity\n";
        return 10;
    }

    SourceMap closure;
    if (!workspace.BuildOriginClosure({4}, closure, message)
        || closure.Documents().size() != 3
        || closure.FindDocument(3) != nullptr
        || closure.FindDocument(1) == nullptr
        || closure.FindDocument(2) == nullptr
        || closure.FindDocument(4) == nullptr)
    {
        std::cerr << "source map origin closure leaked an unrelated document: "
                  << message << '\n';
        return 11;
    }

    std::cout << "Unified source identity/provenance: passed\n";
    return 0;
}
