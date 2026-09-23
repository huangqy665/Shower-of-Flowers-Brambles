#include "mapping_profile.hpp"

#include <algorithm>
#include <utility>

#include "mechanism_ids.hpp"
#include "package_manifest.hpp"

namespace dillen::adapter {

namespace {

bool ValidMappingProfileDefinition(
    const MappingProfileDefinition& definition
) noexcept
{
    return kernel::IsValidMechanismSymbol(
            definition.identity.canonicalName)
        && definition.identity.canonicalName
            == kernel::NormalizeMechanismSymbol(
                definition.identity.canonicalName)
        && definition.identity.version > 0
        && kernel::IsValidPackageContentDigest(
            definition.identity.contentDigest)
        && external::IsValidNormalizedSchemaIdentity(
            definition.inputSchema)
        && kernel::IsValidMechanismSymbol(
            definition.artifactCanonicalName)
        && definition.artifactCanonicalName
            == kernel::NormalizeMechanismSymbol(
                definition.artifactCanonicalName)
        && definition.artifactFormatVersion > 0
        && definition.targetRuleset
        && definition.targetRulesetVersion > 0
        && static_cast<bool>(definition.map);
}

bool IdentityMatches(
    const ProjectionArtifactIdentity& identity,
    const ProjectionArtifactIdentity& expected
) noexcept
{
    return identity.canonicalName == expected.canonicalName
        && identity.formatVersion == expected.formatVersion
        && identity.corpus == expected.corpus
        && identity.importer == expected.importer
        && identity.normalizedCorpus.schema
            == expected.normalizedCorpus.schema
        && identity.normalizedCorpus.schemaVersion
            == expected.normalizedCorpus.schemaVersion
        && identity.normalizedCorpus.contentDigest
            == expected.normalizedCorpus.contentDigest
        && identity.mappingProfile.canonicalName
            == expected.mappingProfile.canonicalName
        && identity.mappingProfile.version
            == expected.mappingProfile.version
        && identity.mappingProfile.contentDigest
            == expected.mappingProfile.contentDigest
        && identity.targetRuleset == expected.targetRuleset
        && identity.targetRulesetVersion == expected.targetRulesetVersion;
}

}

MappingProfileRegisterResult MappingProfileRegistry::Register(
    MappingProfileDefinition definition
)
{
    if (frozen_)
    {
        return MappingProfileRegisterResult::Frozen;
    }
    if (!ValidMappingProfileDefinition(definition))
    {
        return MappingProfileRegisterResult::Invalid;
    }
    const auto existing = std::find_if(
        definitions_.begin(),
        definitions_.end(),
        [&definition](const MappingProfileDefinition& candidate)
        {
            return candidate.identity.canonicalName
                    == definition.identity.canonicalName
                && candidate.identity.version == definition.identity.version;
        }
    );
    if (existing != definitions_.end())
    {
        return MappingProfileRegisterResult::Duplicate;
    }
    definitions_.push_back(std::move(definition));
    return MappingProfileRegisterResult::Added;
}

void MappingProfileRegistry::Freeze()
{
    std::sort(
        definitions_.begin(),
        definitions_.end(),
        [](const MappingProfileDefinition& first,
           const MappingProfileDefinition& second)
        {
            if (first.identity.canonicalName != second.identity.canonicalName)
            {
                return first.identity.canonicalName
                    < second.identity.canonicalName;
            }
            return first.identity.version < second.identity.version;
        }
    );
    frozen_ = true;
}

bool MappingProfileRegistry::IsFrozen() const noexcept
{
    return frozen_;
}

const MappingProfileDefinition* MappingProfileRegistry::Find(
    const std::string& canonicalName,
    std::uint32_t version
) const noexcept
{
    const auto found = std::lower_bound(
        definitions_.begin(),
        definitions_.end(),
        std::make_pair(canonicalName, version),
        [](const MappingProfileDefinition& definition,
           const std::pair<std::string, std::uint32_t>& value)
        {
            return definition.identity.canonicalName < value.first
                || (definition.identity.canonicalName == value.first
                    && definition.identity.version < value.second);
        }
    );
    return found != definitions_.end()
            && found->identity.canonicalName == canonicalName
            && found->identity.version == version
        ? &*found
        : nullptr;
}

MappingCompileReport MappingProfileRegistry::Compile(
    const std::string& canonicalName,
    std::uint32_t version,
    const external::NormalizedExternalDocument& input,
    ProjectionArtifact& output,
    source::SourceDiagnosticBag& diagnostics
) const
{
    output = {};
    if (!frozen_)
    {
        return {
            MappingCompileStatus::RegistryNotFrozen,
            "Mapping Profile Registry is not frozen"
        };
    }
    const MappingProfileDefinition* profile = Find(canonicalName, version);
    if (profile == nullptr)
    {
        return {
            MappingCompileStatus::ProfileNotFound,
            "Mapping Profile was not found"
        };
    }
    std::string message;
    if (!external::ValidateNormalizedExternalDocument(input, message)
        || !(input.schema == profile->inputSchema))
    {
        return {
            MappingCompileStatus::InputSchemaMismatch,
            message.empty()
                ? "Normalized External Document schema does not match the Mapping Profile"
                : std::move(message)
        };
    }

    ProjectionArtifactIdentity expected;
    expected.canonicalName = profile->artifactCanonicalName;
    expected.formatVersion = profile->artifactFormatVersion;
    expected.corpus = input.corpus;
    expected.importer = input.importer;
    expected.normalizedCorpus = {
        input.schema.canonicalName,
        input.schema.version,
        input.identity.contentDigest
    };
    expected.mappingProfile = profile->identity;
    expected.targetRuleset = profile->targetRuleset;
    expected.targetRulesetVersion = profile->targetRulesetVersion;
    output.identity = expected;
    external::NormalizedConsumption consumption;
    consumption.Reset(input);
    if (!profile->map(input, output, consumption, diagnostics)
        || diagnostics.HasErrors())
    {
        output = {};
        return {
            MappingCompileStatus::MappingRejected,
            "Mapping Profile rejected the normalized document"
        };
    }

    // What the mapping did not read.
    //
    // Counted before the projection is sealed, and counted whatever the
    // policy says, so a profile that opted out of the diagnostics still
    // reports its own coverage. The span on each diagnostic is the key's, in
    // the ORIGINAL document -- which is the difference between "this profile
    // ignores something" and "this profile ignores line 412 of
    // corpus/fixture.txt".
    const std::vector<external::NormalizedUnconsumedMember> unconsumed =
        external::CollectUnconsumedMembers(input, consumption);
    const std::size_t members = consumption.MemberCount();
    const std::size_t consumed = consumption.ConsumedCount();
    if (!unconsumed.empty()
        && profile->unconsumed != MappingUnconsumedPolicy::Allow)
    {
        for (const external::NormalizedUnconsumedMember& member : unconsumed)
        {
            const std::string text =
                "Mapping Profile did not consume '" + member.key + "'";
            if (profile->unconsumed == MappingUnconsumedPolicy::Reject)
            {
                diagnostics.Error(
                    "dillen.mapping.unconsumed_member", text, member.span);
            }
            else
            {
                diagnostics.Warning(
                    "dillen.mapping.unconsumed_member", text, member.span);
            }
        }
        if (profile->unconsumed == MappingUnconsumedPolicy::Reject)
        {
            output = {};
            return {
                MappingCompileStatus::UnconsumedInput,
                "Mapping Profile left "
                    + std::to_string(unconsumed.size())
                    + " of " + std::to_string(members)
                    + " normalized members unconsumed",
                members,
                consumed
            };
        }
    }
    if (!IdentityMatches(output.identity, expected)
        || !SealProjectionArtifact(output)
        || !ValidateProjectionArtifact(output, message))
    {
        output = {};
        return {
            MappingCompileStatus::InvalidProjection,
            message.empty()
                ? "Mapping Profile produced an invalid Projection Artifact"
                : std::move(message),
            members,
            consumed
        };
    }
    return {MappingCompileStatus::Compiled, {}, members, consumed};
}

}
