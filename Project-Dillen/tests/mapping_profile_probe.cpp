#include <iostream>
#include <string>

#include "mapping_profile.hpp"

namespace {

dillen::source::SourceSpan Span(
    dillen::source::SourceId source,
    std::size_t begin,
    std::size_t end
)
{
    return {{source, begin, 1, 1}, {source, end, 1, 1}};
}

dillen::external::NormalizedExternalDocument MakeNormalized()
{
    using namespace dillen;
    // Three members, one of which the profile below reads.
    //
    // The fixture used to be a single scalar with no members at all, which
    // made the coverage question unanswerable: a mapping cannot leave
    // anything unread when there is nothing to read. Offsets are stated here
    // because every span the probe checks is arithmetic on them.
    //
    //   value = legacy_value\n     0..20   key 0..5    value 8..20
    //   ignored_one = 1\n         21..36   key 21..32  value 35..36
    //   ignored_two = 2\n         37..52   key 37..48  value 51..52
    const std::string externalBytes =
        "value = legacy_value\nignored_one = 1\nignored_two = 2\n";
    const std::string normalizedBytes = externalBytes;
    external::ExternalDocument externalDocument{
        {
            1,
            source::SourceDocumentKind::External,
            "corpus/value.txt",
            "fixture-1",
            source::ComputeSourceContentDigest(externalBytes),
            static_cast<std::uint64_t>(externalBytes.size())
        },
        "text/x-dillen-test",
        externalBytes
    };
    external::NormalizedExternalDocument document;
    document.identity = {
        2,
        source::SourceDocumentKind::Normalized,
        "normalized/value.dnir",
        "import-1",
        source::ComputeSourceContentDigest(normalizedBytes),
        static_cast<std::uint64_t>(normalizedBytes.size())
    };
    document.corpus = {
        "dillen.test.mapping_corpus",
        "fixture-1",
        external::ComputeExternalCorpusDigest({externalDocument})
    };
    document.importer = {
        "dillen.test.mapping_importer",
        1,
        source::ComputeSourceContentDigest("mapping-importer-v1")
    };
    document.schema = {
        "dillen.test.mapping_schema",
        1,
        source::ComputeSourceContentDigest("mapping-schema-v1")
    };
    document.canonicalBytes = normalizedBytes;
    document.nodes.push_back({
        external::NormalizedNodeKind::Symbol,
        Span(2, 8, 20),
        "legacy_value",
        {},
        {}
    });
    document.nodes.push_back({
        external::NormalizedNodeKind::Integer,
        Span(2, 35, 36),
        "1",
        {},
        {}
    });
    document.nodes.push_back({
        external::NormalizedNodeKind::Integer,
        Span(2, 51, 52),
        "2",
        {},
        {}
    });
    document.nodes.push_back({
        external::NormalizedNodeKind::Object,
        Span(2, 0, normalizedBytes.size()),
        "",
        {},
        {
            {"value", Span(2, 0, 5),
                external::NormalizedRelation::Assign, 0, Span(2, 0, 20)},
            {"ignored_one", Span(2, 21, 32),
                external::NormalizedRelation::Assign, 1, Span(2, 21, 36)},
            {"ignored_two", Span(2, 37, 48),
                external::NormalizedRelation::Assign, 2, Span(2, 37, 52)}
        }
    });
    document.root = 3;
    document.sourceMap.RegisterDocument(externalDocument.identity);
    document.sourceMap.RegisterDocument(document.identity);
    document.sourceMap.Add({
        Span(2, 0, normalizedBytes.size()),
        {{Span(1, 0, externalBytes.size()), "source"}},
        {
            document.importer.canonicalName,
            document.importer.version,
            document.importer.implementationDigest
        }
    });
    std::string message;
    external::SealNormalizedExternalDocument(document, message);
    return document;
}

}

int main()
{
    using namespace dillen;
    const external::NormalizedExternalDocument input = MakeNormalized();
    const adapter::MappingProfileIdentity profileIdentity{
        "dillen.test.generic_mapping",
        1,
        source::ComputeSourceContentDigest("generic-mapping-v1")
    };
    adapter::MappingProfileDefinition profile;
    profile.identity = profileIdentity;
    profile.inputSchema = input.schema;
    profile.artifactCanonicalName = "dillen.test.generic_projection";
    profile.artifactFormatVersion = 1;
    profile.targetRuleset = kernel::StableRulesetId(
        "dillen.test.mapping_target"
    );
    profile.targetRulesetVersion = 1;
    // Reads the root's first member and marks it. Everything else the
    // document carries is left unread on purpose -- that is the case this
    // probe exists to make visible.
    profile.map = [](
        const external::NormalizedExternalDocument& normalized,
        adapter::ProjectionArtifact& output,
        external::NormalizedConsumption& consumption,
        source::SourceDiagnosticBag&
    )
    {
        if (!normalized.nodes[normalized.root].members.empty())
        {
            consumption.MarkMember(normalized.root, 0);
        }
        const std::string generatedBytes =
            "static_definition = { value = legacy_value }\n";
        source::SourceDocumentIdentity generated{
            3,
            source::SourceDocumentKind::Generated,
            "generated/value.ddefinition",
            "mapping-1",
            source::ComputeSourceContentDigest(generatedBytes),
            static_cast<std::uint64_t>(generatedBytes.size())
        };
        output.sourceMap = normalized.sourceMap;
        if (output.sourceMap.RegisterDocument(generated)
                != source::SourceDocumentRegisterResult::Added
            // Attributed to the profile COMPILE STAMPED, not to one the
            // mapping captured. The artifact requires every generated source
            // to name the profile its own identity names, and a mapping that
            // hardcodes a profile identity is wrong the moment the same
            // mapping is registered under a second profile -- which is
            // exactly what the policy cases below do.
            || output.sourceMap.Add({
                Span(3, 0, generatedBytes.size()),
                {{normalized.nodes[normalized.root].span, "normalized"}},
                {
                    output.identity.mappingProfile.canonicalName,
                    output.identity.mappingProfile.version,
                    output.identity.mappingProfile.contentDigest
                }
            }) != source::SourceMapAddResult::Added)
        {
            return false;
        }
        output.sources.push_back({generated, generatedBytes});
        return true;
    };

    // Kept before the move, because the policy cases below register the same
    // mapping again under different settings -- and a moved-from definition
    // registers as invalid, which reads like a policy failure rather than
    // like what it is.
    const adapter::MappingProfileDefinition profileTemplate = profile;
    adapter::MappingProfileRegistry registry;
    if (registry.Register(std::move(profile))
            != adapter::MappingProfileRegisterResult::Added)
    {
        std::cerr << "Mapping Profile registration failed\n";
        return 1;
    }
    registry.Freeze();
    adapter::ProjectionArtifact output;
    source::SourceDiagnosticBag diagnostics;
    const adapter::MappingCompileReport report = registry.Compile(
        profileIdentity.canonicalName,
        profileIdentity.version,
        input,
        output,
        diagnostics
    );
    const std::vector<source::SourceTrace> traces =
        output.sourceMap.TraceToRoots(
            Span(output.sources.front().identity.id, 0,
                output.sources.front().bytes.size())
        );
    if (!report
        || diagnostics.HasErrors()
        || output.identity.corpus != input.corpus
        || output.identity.importer != input.importer
        || output.identity.mappingProfile.canonicalName
            != profileIdentity.canonicalName
        || traces.size() != 1
        || traces.front().size() != 3
        || traces.front().back().span.begin.source != 1)
    {
        std::cerr << "Mapping Profile compile failed: "
                  << report.message << '\n';
        return 2;
    }

    // --- coverage is counted, and the leftovers are diagnosed -------------
    //
    // The mapping above read one member. Under the default policy the rest
    // are WARNINGS -- the rule asks for "preserved or explicitly diagnosed",
    // and refusing would be a stronger rule than the one agreed -- so the
    // compile still succeeds and the numbers still appear.
    if (report.members == 0
        || report.consumedMembers != 1
        || report.consumedMembers >= report.members)
    {
        std::cerr << "Mapping coverage was reported as "
                  << report.consumedMembers << " of " << report.members
                  << ", expected exactly one member of several\n";
        return 3;
    }
    std::size_t unconsumedWarnings = 0;
    bool spanPointsAtTheCorpus = false;
    for (const source::SourceDiagnostic& diagnostic : diagnostics.All())
    {
        if (diagnostic.code != "dillen.mapping.unconsumed_member")
        {
            continue;
        }
        ++unconsumedWarnings;
        if (diagnostic.severity != source::SourceDiagnosticSeverity::Warning)
        {
            std::cerr << "an unconsumed member was not reported as a "
                         "warning under the default policy\n";
            return 3;
        }
        // The span is the KEY's, in the normalized document -- which the
        // source map traces back to the corpus file. A diagnostic saying only
        // "something was ignored" would be true and useless.
        if (diagnostic.span.begin.source != input.identity.id)
        {
            std::cerr << "an unconsumed-member diagnostic carries no span "
                         "into the normalized document\n";
            return 3;
        }
        spanPointsAtTheCorpus =
            !output.sourceMap.TraceToRoots(diagnostic.span).empty();
    }
    if (unconsumedWarnings + report.consumedMembers != report.members
        || !spanPointsAtTheCorpus)
    {
        std::cerr << "the unconsumed members were not all diagnosed: "
                  << unconsumedWarnings << " warnings, "
                  << report.consumedMembers << " consumed, "
                  << report.members << " total\n";
        return 3;
    }

    // --- a profile that claims full coverage is held to it ----------------
    //
    // Same mapping, same document, one field different at registration. The
    // policy is a field rather than a global rule so that a profile over a
    // schema it owns can say so -- and then be wrong loudly.
    {
        adapter::MappingProfileDefinition strict = profileTemplate;
        strict.identity.canonicalName = "dillen.test.strict_mapping";
        strict.unconsumed = adapter::MappingUnconsumedPolicy::Reject;
        adapter::MappingProfileRegistry strictRegistry;
        if (strictRegistry.Register(std::move(strict))
                != adapter::MappingProfileRegisterResult::Added)
        {
            std::cerr << "the strict Mapping Profile did not register\n";
            return 4;
        }
        strictRegistry.Freeze();
        adapter::ProjectionArtifact strictOutput;
        source::SourceDiagnosticBag strictDiagnostics;
        const adapter::MappingCompileReport strictReport =
            strictRegistry.Compile(
                "dillen.test.strict_mapping",
                profileIdentity.version,
                input,
                strictOutput,
                strictDiagnostics
            );
        if (strictReport
            || strictReport.status
                != adapter::MappingCompileStatus::UnconsumedInput
            || !strictDiagnostics.HasErrors()
            || !strictOutput.sources.empty())
        {
            std::cerr << "a profile declaring full coverage compiled with "
                         "members left unread\n";
            return 4;
        }
        // The count is reported on the failure too, because "how far off" is
        // the first thing anybody asks.
        if (strictReport.consumedMembers != 1
            || strictReport.members != report.members)
        {
            std::cerr << "the rejected compile did not report its coverage\n";
            return 4;
        }
    }

    // --- opting out is explicit, and still counted ------------------------
    {
        adapter::MappingProfileDefinition quiet = profileTemplate;
        quiet.identity.canonicalName = "dillen.test.quiet_mapping";
        quiet.unconsumed = adapter::MappingUnconsumedPolicy::Allow;
        adapter::MappingProfileRegistry quietRegistry;
        quietRegistry.Register(std::move(quiet));
        quietRegistry.Freeze();
        adapter::ProjectionArtifact quietOutput;
        source::SourceDiagnosticBag quietDiagnostics;
        const adapter::MappingCompileReport quietReport =
            quietRegistry.Compile(
                "dillen.test.quiet_mapping",
                profileIdentity.version,
                input,
                quietOutput,
                quietDiagnostics
            );
        std::size_t quietWarnings = 0;
        for (const source::SourceDiagnostic& diagnostic
            : quietDiagnostics.All())
        {
            quietWarnings +=
                diagnostic.code == "dillen.mapping.unconsumed_member"
                    ? 1u : 0u;
        }
        if (!quietReport
            || quietWarnings != 0
            || quietReport.consumedMembers != 1
            || quietReport.members != report.members)
        {
            std::cerr << "opting out of the diagnostics also lost the "
                         "coverage numbers, which is the one thing it must "
                         "not do -- status "
                      << static_cast<int>(quietReport.status) << ", "
                      << quietWarnings << " warnings, "
                      << quietReport.consumedMembers << " of "
                      << quietReport.members << ": "
                      << quietReport.message << "\n";
            return 5;
        }
    }

    std::cout << "Normalized IR Mapping Profile compile: passed ("
              << report.consumedMembers << " of " << report.members
              << " members consumed, the rest diagnosed with spans)\n";
    return 0;
}
