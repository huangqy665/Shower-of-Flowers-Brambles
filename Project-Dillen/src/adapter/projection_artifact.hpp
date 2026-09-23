#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "mechanism_ids.hpp"
#include "external_document.hpp"
#include "source_provenance.hpp"

namespace dillen::adapter {

using CorpusSnapshotIdentity = external::ExternalCorpusIdentity;

using ImporterIdentity = external::ExternalImporterIdentity;

struct NormalizedCorpusIdentity
{
    std::string schema;
    std::uint32_t schemaVersion = 0;
    std::string contentDigest;
};

struct MappingProfileIdentity
{
    std::string canonicalName;
    std::uint32_t version = 0;
    std::string contentDigest;
};

struct ProjectionArtifactIdentity
{
    std::string canonicalName;
    std::uint32_t formatVersion = 1;
    CorpusSnapshotIdentity corpus;
    ImporterIdentity importer;
    NormalizedCorpusIdentity normalizedCorpus;
    MappingProfileIdentity mappingProfile;
    kernel::RulesetId targetRuleset;
    std::uint32_t targetRulesetVersion = 0;
    std::string contentDigest;
};

struct ProjectionSource
{
    source::SourceDocumentIdentity identity;
    std::string bytes;
};

struct ProjectionArtifact
{
    ProjectionArtifactIdentity identity;
    std::vector<ProjectionSource> sources;
    source::SourceMap sourceMap;
};

struct ProjectionContract
{
    std::string artifact;
    std::uint32_t artifactFormatVersion = 0;
    std::string importer;
    std::uint32_t importerVersion = 0;
    std::string normalizedSchema;
    std::uint32_t normalizedSchemaVersion = 0;
    std::string mappingProfile;
    std::uint32_t mappingProfileVersion = 0;
    kernel::RulesetId targetRuleset;
    std::uint32_t targetRulesetVersion = 0;
};

bool operator==(
    const ProjectionContract& first,
    const ProjectionContract& second
) noexcept;
bool operator!=(
    const ProjectionContract& first,
    const ProjectionContract& second
) noexcept;
bool operator<(
    const ProjectionContract& first,
    const ProjectionContract& second
) noexcept;

ProjectionContract ContractOf(const ProjectionArtifactIdentity& identity);
bool IsValidProjectionContract(const ProjectionContract& contract) noexcept;
std::string ComputeProjectionArtifactDigest(
    const ProjectionArtifact& artifact
);
bool SealProjectionArtifact(ProjectionArtifact& artifact);
bool ValidateProjectionArtifact(
    const ProjectionArtifact& artifact,
    std::string& message
);
std::string BuildProjectionLockDocument(
    const ProjectionArtifactIdentity& identity
);

}
