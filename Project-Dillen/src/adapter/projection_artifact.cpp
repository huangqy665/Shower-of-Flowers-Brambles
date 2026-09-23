#include "projection_artifact.hpp"

#include <algorithm>
#include <set>
#include <sstream>
#include <tuple>

#include "mechanism_ids.hpp"
#include "package_content_digest.hpp"
#include "package_manifest.hpp"

namespace dillen::adapter {

namespace {

bool ValidName(const std::string& value) noexcept
{
    return kernel::IsValidMechanismSymbol(value)
        && value == kernel::NormalizeMechanismSymbol(value);
}

bool ValidDigest(const std::string& value) noexcept
{
    return kernel::IsValidPackageContentDigest(value);
}

void Text(std::ostringstream& stream, const std::string& value)
{
    stream << value.size() << ':' << value << ';';
}

void IdentityPayload(
    std::ostringstream& stream,
    const ProjectionArtifactIdentity& identity
)
{
    Text(stream, "dillen.projection.artifact.v1");
    Text(stream, identity.canonicalName);
    stream << identity.formatVersion << ';';
    Text(stream, identity.corpus.canonicalName);
    Text(stream, identity.corpus.revision);
    Text(stream, identity.corpus.contentDigest);
    Text(stream, identity.importer.canonicalName);
    stream << identity.importer.version << ';';
    Text(stream, identity.importer.implementationDigest);
    Text(stream, identity.normalizedCorpus.schema);
    stream << identity.normalizedCorpus.schemaVersion << ';';
    Text(stream, identity.normalizedCorpus.contentDigest);
    Text(stream, identity.mappingProfile.canonicalName);
    stream << identity.mappingProfile.version << ';';
    Text(stream, identity.mappingProfile.contentDigest);
    stream << identity.targetRuleset.value << ';'
        << identity.targetRulesetVersion << ';';
}

void SourceIdentityPayload(
    std::ostringstream& stream,
    const source::SourceDocumentIdentity& identity
)
{
    stream << static_cast<std::uint32_t>(identity.kind) << ';';
    Text(stream, identity.canonicalPath);
    Text(stream, identity.revision);
    Text(stream, identity.contentDigest);
    stream << identity.byteSize << ';';
}

void SpanPayload(
    std::ostringstream& stream,
    const source::SourceMap& sourceMap,
    const source::SourceSpan& span
)
{
    const source::SourceDocumentIdentity* document =
        sourceMap.FindDocument(span.begin.source);
    if (document != nullptr)
    {
        SourceIdentityPayload(stream, *document);
    }
    else
    {
        Text(stream, "missing");
    }
    stream << span.begin.offset << ';'
        << span.begin.line << ';'
        << span.begin.column << ';'
        << span.end.offset << ';'
        << span.end.line << ';'
        << span.end.column << ';';
}

}

bool operator==(
    const ProjectionContract& first,
    const ProjectionContract& second
) noexcept
{
    return first.artifact == second.artifact
        && first.artifactFormatVersion == second.artifactFormatVersion
        && first.importer == second.importer
        && first.importerVersion == second.importerVersion
        && first.normalizedSchema == second.normalizedSchema
        && first.normalizedSchemaVersion == second.normalizedSchemaVersion
        && first.mappingProfile == second.mappingProfile
        && first.mappingProfileVersion == second.mappingProfileVersion
        && first.targetRuleset == second.targetRuleset
        && first.targetRulesetVersion == second.targetRulesetVersion;
}

bool operator!=(
    const ProjectionContract& first,
    const ProjectionContract& second
) noexcept
{
    return !(first == second);
}

bool operator<(
    const ProjectionContract& first,
    const ProjectionContract& second
) noexcept
{
    return std::tie(
        first.artifact,
        first.artifactFormatVersion,
        first.importer,
        first.importerVersion,
        first.normalizedSchema,
        first.normalizedSchemaVersion,
        first.mappingProfile,
        first.mappingProfileVersion,
        first.targetRuleset.value,
        first.targetRulesetVersion
    ) < std::tie(
        second.artifact,
        second.artifactFormatVersion,
        second.importer,
        second.importerVersion,
        second.normalizedSchema,
        second.normalizedSchemaVersion,
        second.mappingProfile,
        second.mappingProfileVersion,
        second.targetRuleset.value,
        second.targetRulesetVersion
    );
}

ProjectionContract ContractOf(const ProjectionArtifactIdentity& identity)
{
    return {
        identity.canonicalName,
        identity.formatVersion,
        identity.importer.canonicalName,
        identity.importer.version,
        identity.normalizedCorpus.schema,
        identity.normalizedCorpus.schemaVersion,
        identity.mappingProfile.canonicalName,
        identity.mappingProfile.version,
        identity.targetRuleset,
        identity.targetRulesetVersion
    };
}

bool IsValidProjectionContract(const ProjectionContract& contract) noexcept
{
    return ValidName(contract.artifact)
        && contract.artifactFormatVersion > 0
        && ValidName(contract.importer)
        && contract.importerVersion > 0
        && ValidName(contract.normalizedSchema)
        && contract.normalizedSchemaVersion > 0
        && ValidName(contract.mappingProfile)
        && contract.mappingProfileVersion > 0
        && contract.targetRuleset
        && contract.targetRulesetVersion > 0;
}

std::string ComputeProjectionArtifactDigest(
    const ProjectionArtifact& artifact
)
{
    std::ostringstream payload;
    IdentityPayload(payload, artifact.identity);
    std::vector<const ProjectionSource*> sources;
    sources.reserve(artifact.sources.size());
    for (const ProjectionSource& source : artifact.sources)
        sources.push_back(&source);
    std::sort(
        sources.begin(),
        sources.end(),
        [](const ProjectionSource* first, const ProjectionSource* second)
        {
            return first->identity.canonicalPath
                < second->identity.canonicalPath;
        }
    );
    for (const ProjectionSource* source : sources)
    {
        SourceIdentityPayload(payload, source->identity);
        Text(payload, source->bytes);
    }
    payload << artifact.sourceMap.Documents().size() << ';';
    for (const source::SourceDocumentIdentity& document
        : artifact.sourceMap.Documents())
    {
        SourceIdentityPayload(payload, document);
    }
    payload << artifact.sourceMap.Entries().size() << ';';
    for (const source::SourceMapEntry& entry : artifact.sourceMap.Entries())
    {
        SpanPayload(payload, artifact.sourceMap, entry.output);
        Text(payload, entry.transform.canonicalName);
        payload << entry.transform.version << ';';
        Text(payload, entry.transform.implementationDigest);
        payload << entry.origins.size() << ';';
        for (const source::SourceMapOrigin& origin : entry.origins)
        {
            Text(payload, origin.role);
            SpanPayload(payload, artifact.sourceMap, origin.span);
        }
    }
    const std::string bytes = payload.str();
    return kernel::ComputePackageContentDigest({
        {".dillen/projection.payload", bytes}
    });
}

bool SealProjectionArtifact(ProjectionArtifact& artifact)
{
    for (ProjectionSource& generated : artifact.sources)
    {
        generated.identity.kind = source::SourceDocumentKind::Generated;
        generated.identity.byteSize = static_cast<std::uint64_t>(
            generated.bytes.size()
        );
        generated.identity.contentDigest =
            source::ComputeSourceContentDigest(generated.bytes);
        const source::SourceDocumentIdentity* existing =
            artifact.sourceMap.FindDocument(generated.identity.id);
        const source::SourceDocumentRegisterResult registered =
            existing == nullptr
                ? artifact.sourceMap.RegisterDocument(generated.identity)
                : artifact.sourceMap.ReplaceDocument(generated.identity);
        if (registered != source::SourceDocumentRegisterResult::Added
            && registered != source::SourceDocumentRegisterResult::Replaced
            && registered != source::SourceDocumentRegisterResult::Duplicate)
        {
            return false;
        }
    }
    artifact.identity.contentDigest.clear();
    artifact.identity.contentDigest = ComputeProjectionArtifactDigest(
        artifact
    );
    std::string message;
    return ValidateProjectionArtifact(artifact, message);
}

bool ValidateProjectionArtifact(
    const ProjectionArtifact& artifact,
    std::string& message
)
{
    message.clear();
    const ProjectionArtifactIdentity& identity = artifact.identity;
    if (!IsValidProjectionContract(ContractOf(identity))
        || !ValidName(identity.corpus.canonicalName)
        || identity.corpus.revision.empty()
        || !ValidDigest(identity.corpus.contentDigest)
        || !ValidDigest(identity.importer.implementationDigest)
        || !ValidDigest(identity.normalizedCorpus.contentDigest)
        || !ValidDigest(identity.mappingProfile.contentDigest)
        || !ValidDigest(identity.contentDigest))
    {
        message = "Projection Artifact identity is invalid";
        return false;
    }
    if (artifact.sources.empty())
    {
        message = "Projection Artifact contains no generated source";
        return false;
    }
    std::string sourceMapMessage;
    if (!artifact.sourceMap.Validate(sourceMapMessage))
    {
        message = "Projection Artifact " + sourceMapMessage;
        return false;
    }
    std::set<std::string> paths;
    std::set<source::SourceId> sourceIds;
    for (const ProjectionSource& generated : artifact.sources)
    {
        const source::SourceDocumentIdentity* registered =
            artifact.sourceMap.FindDocument(generated.identity.id);
        if (generated.bytes.empty()
            || generated.identity.kind
                != source::SourceDocumentKind::Generated
            || !source::IsValidSourceDocumentIdentity(generated.identity)
            || generated.identity.byteSize != generated.bytes.size()
            || generated.identity.contentDigest
                != source::ComputeSourceContentDigest(generated.bytes)
            || registered == nullptr
            || *registered != generated.identity
            || !paths.insert(generated.identity.canonicalPath).second
            || !sourceIds.insert(generated.identity.id).second)
        {
            message = "Projection Artifact source is invalid or duplicated";
            return false;
        }
        if (!artifact.sourceMap.CoversDocument(generated.identity.id))
        {
            message = "Projection Artifact generated source is not fully covered by provenance";
            return false;
        }
        bool mapped = false;
        for (const source::SourceMapEntry& entry
            : artifact.sourceMap.Entries())
        {
            if (entry.output.begin.source == generated.identity.id)
            {
                if (entry.transform.canonicalName
                        != identity.mappingProfile.canonicalName
                    || entry.transform.version
                        != identity.mappingProfile.version
                    || entry.transform.implementationDigest
                        != identity.mappingProfile.contentDigest)
                {
                    message = "Projection Artifact Mapping Profile provenance does not match its identity";
                    return false;
                }
                const std::vector<source::SourceTrace> traces =
                    artifact.sourceMap.TraceToRoots(entry.output);
                if (traces.empty())
                {
                    message = "Projection Artifact provenance does not reach an external root";
                    return false;
                }
                for (const source::SourceTrace& trace : traces)
                {
                    bool passedNormalized = false;
                    for (const source::SourceTraceFrame& frame : trace)
                    {
                        const source::SourceDocumentIdentity* document =
                            artifact.sourceMap.FindDocument(
                                frame.span.begin.source);
                        passedNormalized = passedNormalized
                            || (document != nullptr
                                && document->kind
                                    == source::SourceDocumentKind::Normalized);
                    }
                    const source::SourceDocumentIdentity* root = trace.empty()
                        ? nullptr
                        : artifact.sourceMap.FindDocument(
                            trace.back().span.begin.source);
                    if (!passedNormalized
                        || root == nullptr
                        || (root->kind != source::SourceDocumentKind::External
                            && root->kind
                                != source::SourceDocumentKind::Authored))
                    {
                        message = "Projection Artifact provenance must pass through normalized input to an external or authored root";
                        return false;
                    }
                }
                mapped = true;
            }
        }
        if (!mapped)
        {
            message = "Projection Artifact generated source has no provenance";
            return false;
        }
    }
    ProjectionArtifact copy = artifact;
    copy.identity.contentDigest.clear();
    if (ComputeProjectionArtifactDigest(copy) != identity.contentDigest)
    {
        message = "Projection Artifact digest does not match its contents";
        return false;
    }
    return true;
}

std::string BuildProjectionLockDocument(
    const ProjectionArtifactIdentity& identity
)
{
    std::ostringstream stream;
    stream << "projection_lock = {\n"
        << "  artifact = \"" << identity.canonicalName << "\"\n"
        << "  format_version = " << identity.formatVersion << "\n"
        << "  corpus = \"" << identity.corpus.canonicalName << "\"\n"
        << "  corpus_revision = \"" << identity.corpus.revision << "\"\n"
        << "  corpus_digest = \"" << identity.corpus.contentDigest << "\"\n"
        << "  importer = \"" << identity.importer.canonicalName << "\"\n"
        << "  importer_version = " << identity.importer.version << "\n"
        << "  importer_digest = \""
        << identity.importer.implementationDigest << "\"\n"
        << "  normalized_schema = \""
        << identity.normalizedCorpus.schema << "\"\n"
        << "  normalized_schema_version = "
        << identity.normalizedCorpus.schemaVersion << "\n"
        << "  normalized_digest = \""
        << identity.normalizedCorpus.contentDigest << "\"\n"
        << "  mapping_profile = \""
        << identity.mappingProfile.canonicalName << "\"\n"
        << "  mapping_version = " << identity.mappingProfile.version << "\n"
        << "  mapping_digest = \""
        << identity.mappingProfile.contentDigest << "\"\n"
        << "  target_ruleset = " << identity.targetRuleset.value << "\n"
        << "  target_ruleset_version = "
        << identity.targetRulesetVersion << "\n"
        << "  projection_digest = \"" << identity.contentDigest << "\"\n"
        << "}\n";
    return stream.str();
}

}
