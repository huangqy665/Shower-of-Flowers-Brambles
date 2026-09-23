#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "external_document.hpp"
#include "projection_artifact.hpp"
#include "source_diagnostic.hpp"

namespace dillen::adapter {

// A mapping reads a normalized document, writes a projection, and MARKS what
// it read.
//
// The marking is the third parameter and it is not optional, because the
// alternative -- a profile that quietly handles three of forty members -- is
// indistinguishable from one that handles all forty until somebody counts.
// See NormalizedConsumption for why this cannot be enforced, only counted.
using MappingFunction = std::function<bool(
    const external::NormalizedExternalDocument&,
    ProjectionArtifact&,
    external::NormalizedConsumption&,
    source::SourceDiagnosticBag&
)>;

// What a profile wants done about the members it did not read.
enum class MappingUnconsumedPolicy
{
    // Reported as warnings, each with the span of the original key, and the
    // compile succeeds. This is the default because it is exactly what the
    // rule asks for -- "preserved or explicitly diagnosed, never silently
    // dropped" -- and no more. Refusing would be a stronger rule than the one
    // that was agreed.
    Diagnose,
    // The profile claims to consume everything it is given. Anything left
    // over fails the compile. For a profile over a schema it owns, this is
    // the honest setting.
    Reject,
    // Deliberately silent. A profile that sets this is saying, in writing and
    // at its registration site, that the unread members do not matter -- and
    // the count still appears in the report, so the claim stays checkable.
    Allow
};

struct MappingProfileDefinition
{
    MappingProfileIdentity identity;
    external::NormalizedSchemaIdentity inputSchema;
    std::string artifactCanonicalName;
    std::uint32_t artifactFormatVersion = 1;
    kernel::RulesetId targetRuleset;
    std::uint32_t targetRulesetVersion = 0;
    MappingUnconsumedPolicy unconsumed = MappingUnconsumedPolicy::Diagnose;
    MappingFunction map;
};

enum class MappingProfileRegisterResult
{
    Added,
    Duplicate,
    Invalid,
    Frozen
};

enum class MappingCompileStatus
{
    Compiled,
    RegistryNotFrozen,
    ProfileNotFound,
    InputSchemaMismatch,
    MappingRejected,
    InvalidProjection,
    // The profile declared Reject and left members unread.
    UnconsumedInput
};

struct MappingCompileReport
{
    MappingCompileStatus status = MappingCompileStatus::InvalidProjection;
    std::string message;
    // Counted on every compile, whatever the policy. A profile that opted out
    // of the diagnostics still reports its coverage here, which is the whole
    // point: opting out of the noise is not the same as opting out of the
    // number.
    std::size_t members = 0;
    std::size_t consumedMembers = 0;

    explicit operator bool() const noexcept
    {
        return status == MappingCompileStatus::Compiled;
    }
};

class MappingProfileRegistry
{
public:
    MappingProfileRegisterResult Register(
        MappingProfileDefinition definition
    );
    void Freeze();
    bool IsFrozen() const noexcept;
    const MappingProfileDefinition* Find(
        const std::string& canonicalName,
        std::uint32_t version
    ) const noexcept;
    MappingCompileReport Compile(
        const std::string& canonicalName,
        std::uint32_t version,
        const external::NormalizedExternalDocument& input,
        ProjectionArtifact& output,
        source::SourceDiagnosticBag& diagnostics
    ) const;

private:
    std::vector<MappingProfileDefinition> definitions_;
    bool frozen_ = false;
};

}
