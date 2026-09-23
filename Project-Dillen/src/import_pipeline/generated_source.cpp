#include "generated_source.hpp"

#include <algorithm>

namespace dillen::importing {

GeneratedSourceReport ParseGeneratedSources(
    const adapter::ProjectionArtifact& artifact,
    const parser::TemplateRegistry& templates,
    const parser::ParserRegistry& parsers,
    parser::ParseWorkspace& workspace,
    parser::DiagnosticBag& diagnostics
)
{
    std::string message;
    if (!adapter::ValidateProjectionArtifact(artifact, message))
    {
        return {
            GeneratedSourceStatus::ArtifactInvalid,
            message.empty() ? "the Projection Artifact is invalid" : message
        };
    }
    if (!templates.IsFrozen() || !parsers.IsFrozen())
    {
        return {
            GeneratedSourceStatus::ArtifactInvalid,
            "the template and parser registries must be frozen before "
            "generated source is parsed"
        };
    }

    const source::SourceMap sourceMapBefore = workspace.sourceMap;
    std::vector<std::pair<source::SourceId, source::SourceId>> remappedIds;
    if (workspace.sourceMap.MergeFrom(
            artifact.sourceMap,
            remappedIds,
            message) != source::SourceMapMergeResult::Merged)
    {
        workspace.sourceMap = sourceMapBefore;
        return {
            GeneratedSourceStatus::SourceMapConflict,
            message.empty()
                ? "the Projection Artifact Source Map could not be merged"
                : std::move(message)
        };
    }
    const auto remapped = [&remappedIds](source::SourceId id)
    {
        const auto found = std::lower_bound(
            remappedIds.begin(),
            remappedIds.end(),
            id,
            [](const auto& entry, source::SourceId value)
            {
                return entry.first < value;
            }
        );
        return found != remappedIds.end() && found->first == id
            ? found->second
            : source::kInvalidSourceId;
    };
    const std::string sourceLayerName = "generated."
        + artifact.identity.canonicalName + "."
        + artifact.identity.contentDigest.substr(0, 16);

    const std::size_t before = workspace.files.size();
    for (const adapter::ProjectionSource& generated : artifact.sources)
    {
        const source::SourceId sourceId = remapped(generated.identity.id);
        const std::optional<parser::TemplateMatch> match =
            templates.Match(generated.identity.canonicalPath);
        if (!match || sourceId == source::kInvalidSourceId)
        {
            workspace.files.resize(before);
            workspace.sourceMap = sourceMapBefore;
            return {
                !match
                    ? GeneratedSourceStatus::Unclassified
                    : GeneratedSourceStatus::SourceMapConflict,
                !match
                    ? "generated source '" + generated.identity.canonicalPath
                        + "' matches no registered template"
                    : "generated source identity was absent from its Source Map"
            };
        }

        parser::ParsedFile parsed;
        parsed.catalog.virtualPath = generated.identity.canonicalPath;
        // No physical path: these bytes were never a file. Leaving it empty
        // rather than inventing one keeps "where did this come from" a
        // question only the Source Map answers.
        parsed.catalog.sourceLayerName = sourceLayerName;
        parsed.catalog.size = generated.bytes.size();
        parsed.catalog.fingerprint = parser::ComputeSourceFingerprint(
            generated.bytes);
        parsed.catalog.encoding = parser::SourceEncoding::Utf8;
        parsed.catalog.disposition = parser::CatalogDisposition::Active;
        parsed.catalog.match = match;
        parsed.source = parser::SourceBuffer(
            sourceId,
            generated.identity.canonicalPath,
            {},
            generated.bytes,
            parser::SourceEncoding::Utf8,
            source::SourceDocumentKind::Generated,
            generated.identity.revision
        );
        workspace.files.push_back(std::move(parsed));
        parser::ParsedFile& stored = workspace.files.back();
        stored.result = parsers.Parse(
            stored.source,
            *stored.catalog.match,
            diagnostics
        );
        if (!stored.result.success)
        {
            return {
                GeneratedSourceStatus::ParseFailed,
                "generated source '" + generated.identity.canonicalPath
                    + "' did not parse",
                workspace.files.size() - before
            };
        }
    }
    return {
        GeneratedSourceStatus::Parsed,
        {},
        workspace.files.size() - before
    };
}

}
