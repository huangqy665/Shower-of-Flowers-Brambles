// An error in generated Dillen source, traced back to the line of the corpus
// file that caused it.
//
// This is the end of the chain the last few rounds have been building:
//
//     corpus file -> Normalized External Document -> Projection Artifact
//                 -> generated Dillen source -> Authoring Pipeline -> error
//
// Every hop already recorded its own provenance. What was missing was the last
// one: generated source entered the pipeline as anonymous bytes, so a
// diagnostic could say "line 3 of definitions/probe.ddefinition" and stop
// there. The information to say "because line 2 of corpus/probe.txt says `}`"
// existed at every step and was dropped at the door.
//
// So the assertion here is deliberately not "the chain is wired up". It is the
// thing a person actually needs: take a real diagnostic, hand its span to the
// Source Map, and get back a LINE NUMBER IN THE CORPUS. A probe that only
// checked the links existed would pass with every span pointing at byte zero.
//
// The corpus is synthetic and carries no HOI3 vocabulary, per the acceptance
// rule for this stage: what is being verified is the pipeline, and a fixture
// borrowed from the real corpus would verify the fixture too.
#include <cstddef>
#include <set>
#include <iostream>
#include <string>
#include <vector>

#include "authoring_pipeline.hpp"
#include "external_document.hpp"
#include "generated_source.hpp"
#include "mapping_profile.hpp"
#include "resolver.hpp"

namespace
{
using namespace dillen;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "generated source trace: " << what << '\n';
        ++failures;
    }
}

// The corpus. Line 2 carries a value that cannot survive into Dillen source:
// a bare closing brace. A faithful mapping copies a value it does not
// understand rather than guessing, which is how an unrepresentable token
// reaches the Dillen parser -- and is exactly the case where "which line of
// which file" is the only useful thing a diagnostic can say.
//
//   line 1:  name = probe_value        offsets  0..18
//   line 2:  broken = }                offsets 19..29, the '}' at 28
const std::string kCorpus = "name = probe_value\nbroken = }\n";

// The generated Dillen source. Byte offsets are stated because every span
// below is arithmetic on them.
//
//   line 1:  static_definition = {      0..21
//   line 2:      name = probe_value     22..44
//   line 3:      broken = }             45..59   the '}' at 58
//   line 4:  }                          60..61
const std::string kGenerated =
    "static_definition = {\n    name = probe_value\n    broken = }\n}\n";

constexpr source::SourceId kCorpusId = 1;
constexpr source::SourceId kNormalizedId = 2;
constexpr source::SourceId kGeneratedId = 3;

// A span with REAL line and column, computed from the byte offset.
//
// Placeholder line/column would have let every assertion below pass while the
// answer a person reads -- "line 2" -- stayed wrong.
source::SourceSpan Span(
    source::SourceId id,
    const std::string& text,
    std::size_t begin,
    std::size_t end
)
{
    const auto locate = [&text, id](std::size_t offset)
    {
        std::uint32_t line = 1;
        std::uint32_t column = 1;
        for (std::size_t at = 0; at < offset && at < text.size(); ++at)
        {
            if (text[at] == '\n')
            {
                ++line;
                column = 1;
            }
            else
            {
                ++column;
            }
        }
        return source::SourceLocation{id, offset, line, column};
    };
    return {locate(begin), locate(end)};
}

}

int main()
{
    // --- corpus -> normalized ---------------------------------------------
    external::ExternalDocument corpus{
        {
            kCorpusId,
            source::SourceDocumentKind::External,
            "corpus/probe.txt",
            "fixture-1",
            source::ComputeSourceContentDigest(kCorpus),
            static_cast<std::uint64_t>(kCorpus.size())
        },
        "text/x-dillen-test",
        kCorpus
    };

    external::NormalizedExternalDocument normalized;
    normalized.identity = {
        kNormalizedId,
        source::SourceDocumentKind::Normalized,
        "normalized/probe.dnir",
        "import-1",
        source::ComputeSourceContentDigest(kCorpus),
        static_cast<std::uint64_t>(kCorpus.size())
    };
    normalized.corpus = {
        "dillen.test.trace_corpus",
        "fixture-1",
        external::ComputeExternalCorpusDigest({corpus})
    };
    normalized.importer = {
        "dillen.test.trace_importer",
        1,
        source::ComputeSourceContentDigest("trace-importer-v1")
    };
    normalized.schema = {
        "dillen.test.trace_schema",
        1,
        source::ComputeSourceContentDigest("trace-schema-v1")
    };
    normalized.canonicalBytes = kCorpus;
    // The normalized form mirrors the corpus byte for byte here, so its spans
    // are the corpus's own offsets. A real importer would rewrite the text and
    // its Source Map would carry the difference; keeping them identical makes
    // the line numbers below checkable by eye.
    normalized.nodes.push_back({
        external::NormalizedNodeKind::Symbol,
        Span(kNormalizedId, kCorpus, 7, 18),
        "probe_value",
        {},
        {}
    });
    normalized.nodes.push_back({
        external::NormalizedNodeKind::Symbol,
        Span(kNormalizedId, kCorpus, 28, 29),
        "}",
        {},
        {}
    });
    normalized.nodes.push_back({
        external::NormalizedNodeKind::Object,
        Span(kNormalizedId, kCorpus, 0, kCorpus.size()),
        "",
        {},
        {
            {"name", Span(kNormalizedId, kCorpus, 0, 4),
                external::NormalizedRelation::Assign, 0,
                Span(kNormalizedId, kCorpus, 0, 18)},
            {"broken", Span(kNormalizedId, kCorpus, 19, 25),
                external::NormalizedRelation::Assign, 1,
                Span(kNormalizedId, kCorpus, 19, 29)}
        }
    });
    normalized.root = 2;
    normalized.sourceMap.RegisterDocument(corpus.identity);
    normalized.sourceMap.RegisterDocument(normalized.identity);
    // PER-MEMBER entries, not one for the whole document.
    //
    // The first version of this probe mapped the whole normalized document to
    // the whole corpus file in a single entry, and every trace came back
    // pointing at corpus line 1 -- the file's own start. The chain existed and
    // the answer was useless. Precision is not a property of the chain having
    // links; it is a property of each link being as narrow as the thing it
    // describes, and the narrowest link in the chain is the one that decides.
    const source::SourceTransformIdentity importerTransform{
        normalized.importer.canonicalName,
        normalized.importer.version,
        normalized.importer.implementationDigest
    };
    const std::size_t corpusRegions[2][2] = {{0, 18}, {19, 29}};
    for (const auto& line : corpusRegions)
    {
        normalized.sourceMap.Add({
            Span(kNormalizedId, kCorpus, line[0], line[1]),
            {{Span(kCorpusId, kCorpus, line[0], line[1]), "source"}},
            importerTransform
        });
    }
    std::string message;
    if (!external::SealNormalizedExternalDocument(normalized, message))
    {
        std::cerr << "generated source trace: the normalized fixture is "
                     "invalid: " << message << '\n';
        return 1;
    }

    // --- normalized -> generated ------------------------------------------
    const adapter::MappingProfileIdentity profileIdentity{
        "dillen.test.trace_mapping",
        1,
        source::ComputeSourceContentDigest("trace-mapping-v1")
    };
    adapter::MappingProfileDefinition profile;
    profile.identity = profileIdentity;
    profile.inputSchema = normalized.schema;
    profile.artifactCanonicalName = "dillen.test.trace_projection";
    profile.artifactFormatVersion = 1;
    profile.targetRuleset = kernel::StableRulesetId("dillen.test.trace_root");
    profile.targetRulesetVersion = 1;
    // Claims full coverage, and delivers it: both members are read and copied.
    profile.unconsumed = adapter::MappingUnconsumedPolicy::Reject;
    profile.map = [](
        const external::NormalizedExternalDocument& input,
        adapter::ProjectionArtifact& output,
        external::NormalizedConsumption& consumption,
        source::SourceDiagnosticBag&
    )
    {
        const external::NormalizedNode& root = input.nodes[input.root];
        consumption.MarkSubtree(input, input.root);

        source::SourceDocumentIdentity generated{
            kGeneratedId,
            source::SourceDocumentKind::Generated,
            "definitions/probe.ddefinition",
            "mapping-1",
            source::ComputeSourceContentDigest(kGenerated),
            static_cast<std::uint64_t>(kGenerated.size())
        };
        output.sourceMap = input.sourceMap;
        if (output.sourceMap.RegisterDocument(generated)
            != source::SourceDocumentRegisterResult::Added)
        {
            return false;
        }
        const source::SourceTransformIdentity transform{
            output.identity.mappingProfile.canonicalName,
            output.identity.mappingProfile.version,
            output.identity.mappingProfile.contentDigest
        };
        // PER-STATEMENT entries, not one for the whole file.
        //
        // A single whole-file entry would make the chain exist and the answer
        // useless: every diagnostic anywhere in the generated source would
        // trace to "the corpus", with no line. The generated line for each
        // member points at THAT member's span, which is where the precision
        // comes from.
        const std::size_t regions[2][3] = {
            {0, 45, 0},
            {45, kGenerated.size(), 1}
        };
        for (const auto& region : regions)
        {
            if (output.sourceMap.Add({
                    Span(kGeneratedId, kGenerated, region[0], region[1]),
                    {{root.members[region[2]].span, "member"}},
                    transform
                }) != source::SourceMapAddResult::Added)
            {
                return false;
            }
        }
        output.sources.push_back({generated, kGenerated});
        return true;
    };

    adapter::MappingProfileRegistry mappings;
    if (mappings.Register(std::move(profile))
        != adapter::MappingProfileRegisterResult::Added)
    {
        std::cerr << "generated source trace: the mapping did not register\n";
        return 1;
    }
    mappings.Freeze();

    adapter::ProjectionArtifact artifact;
    source::SourceDiagnosticBag mappingDiagnostics;
    const adapter::MappingCompileReport mapped = mappings.Compile(
        profileIdentity.canonicalName,
        profileIdentity.version,
        normalized,
        artifact,
        mappingDiagnostics
    );
    if (!mapped)
    {
        std::cerr << "generated source trace: the mapping failed: "
                  << mapped.message << '\n';
        return 2;
    }
    Check(mapped.consumedMembers == mapped.members && mapped.members == 2,
        "the mapping claimed full coverage and did not deliver it: "
            + std::to_string(mapped.consumedMembers) + " of "
            + std::to_string(mapped.members));

    // --- generated -> authoring -------------------------------------------
    const std::string rulesetName = "dillen.test.trace_root";
    authoring::AuthoringLaunchSelection selection;
    selection.root = {
        kernel::StableRulesetId(rulesetName), rulesetName, 1};
    authoring::AuthoringSession session(std::move(selection));
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::Resolver resolver;
    if (!session.Register(templates, parsers, resolver))
    {
        std::cerr << "generated source trace: registration failed\n";
        return 3;
    }
    templates.Freeze();
    parsers.Freeze();
    resolver.Freeze();

    parser::ParseWorkspace workspace;
    parser::DiagnosticBag diagnostics;
    const importing::GeneratedSourceReport report =
        importing::ParseGeneratedSources(
            artifact, templates, parsers, workspace, diagnostics);

    // The generated source is deliberately bad, so parsing it must fail --
    // and it must fail with a DIAGNOSTIC, not by being skipped.
    Check(report.status == importing::GeneratedSourceStatus::ParseFailed,
        "the generated source parsed cleanly, so there is no diagnostic to "
        "trace -- the fixture is supposed to be broken");
    Check(workspace.files.size() == 1,
        "the generated source did not enter the workspace");
    if (!workspace.files.empty())
    {
        // The one line the whole mechanism rests on.
        Check(workspace.files.front().source.Id() == kGeneratedId,
            "the generated source entered the pipeline under a different "
            "SourceId than its artifact gave it -- every trace below would "
            "then be tracing the wrong document");
        Check(workspace.files.front().source.Identity().kind
                == source::SourceDocumentKind::Generated,
            "the generated source is not marked as generated");
        Check(workspace.files.front().catalog.fingerprint != 0,
            "the generated source entered Authoring without a Source Lock fingerprint");
    }
    Check(diagnostics.HasErrors(), "parsing the bad source reported nothing");

    // --- the answer a person needs ----------------------------------------
    //
    // Take each diagnostic that carries a span in the generated document,
    // hand it to the artifact's Source Map, and see where it lands.
    std::size_t traced = 0;
    std::size_t reachedCorpus = 0;
    std::set<std::uint32_t> corpusLines;
    const source::SourceSpan brokenGenerated = Span(
        kGeneratedId, kGenerated, 45, kGenerated.size());
    for (const parser::Diagnostic& diagnostic : diagnostics.All())
    {
        if (diagnostic.span.begin.source != kGeneratedId
            || !diagnostic.span.Intersects(brokenGenerated))
        {
            continue;
        }
        ++traced;
        const std::vector<source::SourceTrace> traces =
            workspace.sourceMap.TraceToRoots(diagnostic.span);
        for (const source::SourceTrace& trace : traces)
        {
            if (trace.empty()
                || trace.back().span.begin.source != kCorpusId)
            {
                continue;
            }
            ++reachedCorpus;
            corpusLines.insert(trace.back().span.begin.line);
        }
    }
    const std::uint32_t corpusLine =
        corpusLines.empty() ? 0u : *corpusLines.begin();
    Check(traced > 0,
        "no diagnostic carried a span in the generated document, so nothing "
        "could be traced");
    Check(reachedCorpus > 0,
        "a diagnostic on generated source did not trace back to the corpus "
        "at all");
    // THE assertion. Line 2 is `broken = }`; line 1 is the value that is fine.
    // THE assertion, and it is about EXACTNESS rather than reachability: the
    // set of corpus lines reached must be {2} and nothing else. Line 1 is the
    // value that parses fine, so a trace landing there -- or landing on both
    // -- means the map is answering with a region instead of a location.
    Check(corpusLines.size() == 1 && corpusLine == 2,
        "the error traced back to corpus line(s) "
            + [&corpusLines]
            {
                std::string text;
                for (const std::uint32_t line : corpusLines)
                {
                    text += (text.empty() ? "" : ",")
                        + std::to_string(line);
                }
                return text.empty() ? std::string("none") : text;
            }()
            + ", expected exactly 2 -- line 1 is the value that parses, and a "
              "trace that also lands there is pointing at a region rather "
              "than at the text that broke");

    // A span the map does not cover traces nowhere, rather than to whatever
    // happens to be first. Without this, "it traced" would be satisfied by a
    // map that answered every question with the same answer.
    {
        const std::vector<source::SourceTrace> stray =
            artifact.sourceMap.TraceToRoots(
                {{99, 0, 1, 1}, {99, 4, 1, 5}});
        Check(stray.empty(),
            "a span in an unknown document produced a trace");
    }

    if (failures != 0)
    {
        std::cerr << "generated source trace: " << failures
                  << " failure(s)\n";
        return 4;
    }
    std::cout << "generated source trace: passed (a parse error in generated "
                 "Dillen source traced to corpus/probe.txt line "
              << corpusLine << ")\n";
    return 0;
}
