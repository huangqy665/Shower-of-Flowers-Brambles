#include "mechanism_ids.hpp"

#include "hash_primitive.hpp"

namespace dillen::kernel {

namespace {

// The arithmetic moved to dillen::hash_register; what stays here is the
// POLICY -- which domain tag each identity carries and what goes into a
// composite one. That split is the point: the mixer is shared because there
// is no reason for two of it, and the tags are not because they are what
// keeps an Entity type and a Component type of the same name apart.
//
// Every value below is recorded in tests/stable_identity_golden_probe.cpp.
// This delegation changed none of them, which is the only acceptable outcome
// for a hash that is written into save files.

std::uint64_t HashText(std::string_view domain, std::string_view text)
{
    return hash_register::HashSymbol(domain, text);
}

// An in-place adapter over the shared mixer. Kept because the five composite
// identities below read as a sequence of appends, and rewriting them as
// nested calls would obscure the one thing that matters about them: the
// ORDER, which is what their frozen values depend on.
void AppendUnsigned(std::uint64_t& hash, std::uint64_t value)
{
    hash = hash_register::MixUnsigned(hash, value);
}

std::uint64_t HashDefinition(
    MechanismTypeId type,
    std::string_view canonicalName
)
{
    // The type is mixed AFTER the name, not before it. That is not the shape
    // a reader would guess -- HashText already tags the domain up front --
    // but it is the shape every existing id was minted with.
    return hash_register::Finish(hash_register::MixUnsigned(
        HashText("mechanism_definition:", canonicalName),
        type.value
    ));
}

std::uint64_t HashInstance(
    MechanismDefinitionId definition,
    std::uint64_t creationOrdinal
)
{
    return hash_register::Finish(hash_register::MixUnsigned(
        hash_register::MixUnsigned(
            HashText("mechanism_instance:", "v1"),
            definition.value
        ),
        creationOrdinal
    ));
}

}

std::string NormalizeMechanismSymbol(std::string_view symbol)
{
    std::string normalized(symbol);
    for (char& character : normalized)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
        else if (character == '\\')
        {
            character = '/';
        }
    }
    return normalized;
}

ContextProgramId StableContextProgramId(std::string_view canonicalName)
{
    return {HashText("context_program.v1:", canonicalName)};
}

ContextEntryId StableContextEntryId(ContextProgramId program, std::string_view name)
{
    return {hash_register::Finish(hash_register::MixUnsigned(
        HashText("context_entry.v1:", name), program.value))};
}

ContextPredicateId StableContextPredicateId(ContextProgramId program, std::string_view name)
{
    return {hash_register::Finish(hash_register::MixUnsigned(
        HashText("context_predicate.v1:", name), program.value))};
}

bool IsValidMechanismSymbol(std::string_view symbol) noexcept
{
    if (symbol.empty())
    {
        return false;
    }
    bool hasAlphaNumeric = false;
    for (const char character : symbol)
    {
        const bool alphaNumeric =
            (character >= 'a' && character <= 'z')
            || (character >= '0' && character <= '9');
        hasAlphaNumeric = hasAlphaNumeric || alphaNumeric;
        if (!alphaNumeric
            && character != '_'
            && character != '-'
            && character != '.'
            && character != ':'
            && character != '/')
        {
            return false;
        }
    }
    return hasAlphaNumeric
        && symbol.front() != '.'
        && symbol.front() != ':'
        && symbol.front() != '/'
        && symbol.back() != '.'
        && symbol.back() != ':'
        && symbol.back() != '/';
}

MechanismTypeId StableMechanismTypeId(std::string_view canonicalName)
{
    return {HashText(
        "mechanism_type:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

MechanismDefinitionId StableMechanismDefinitionId(
    MechanismTypeId type,
    std::string_view canonicalName
)
{
    return {HashDefinition(
        type,
        NormalizeMechanismSymbol(canonicalName)
    )};
}

MechanismInstanceId StableMechanismInstanceId(
    MechanismDefinitionId definition,
    std::uint64_t creationOrdinal
)
{
    return {HashInstance(definition, creationOrdinal)};
}

AlgorithmId StableAlgorithmId(std::string_view canonicalName)
{
    return {HashText(
        "mechanism_algorithm:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

PackageId StablePackageId(std::string_view canonicalName)
{
    return {HashText(
        "dillen_package:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

RulesetId StableRulesetId(std::string_view canonicalName)
{
    return {HashText(
        "dillen_ruleset:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

CapabilityId StableCapabilityId(std::string_view canonicalName)
{
    return {HashText(
        "runtime_capability:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

AlgorithmEventTypeId StableAlgorithmEventTypeId(
    std::string_view canonicalName
)
{
    return {HashText(
        "algorithm_event_type:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

AlgorithmEventTypeId CapabilityDeliveryEventType(
    std::string_view capabilityCanonicalName
)
{
    return {HashText(
        "capability_delivery:",
        NormalizeMechanismSymbol(capabilityCanonicalName)
    )};
}

AlgorithmEventTypeId ContextCallEventType()
{
    return {HashText("context_call:", "v1")};
}

RngStreamId StableRngStreamId(std::string_view canonicalName)
{
    return {HashText(
        "rng_stream:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

EntityTypeId StableEntityTypeId(std::string_view canonicalName)
{
    return {HashText(
        "entity_type:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

EntityDefinitionId StableEntityDefinitionId(
    EntityTypeId type,
    std::string_view canonicalName
)
{
    return {HashDefinition(
        MechanismTypeId{type.value},
        "entity:" + NormalizeMechanismSymbol(canonicalName)
    )};
}

EntityId StableEntityId(
    EntityDefinitionId definition,
    std::uint64_t creationOrdinal
)
{
    return {HashInstance(
        MechanismDefinitionId{definition.value},
        creationOrdinal
    )};
}

ComponentTypeId StableComponentTypeId(std::string_view canonicalName)
{
    return {HashText(
        "component_type:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

RelationTypeId StableRelationTypeId(std::string_view canonicalName)
{
    return {HashText(
        "relation_type:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

RelationDefinitionId StableRelationDefinitionId(
    RelationTypeId type,
    std::string_view canonicalName
)
{
    return {HashDefinition(
        MechanismTypeId{type.value},
        "relation_definition:"
            + NormalizeMechanismSymbol(canonicalName)
    )};
}

RelationId StableRelationId(
    RelationTypeId type,
    EntityId source,
    EntityId target
)
{
    std::uint64_t hash = HashText("relation:", "v1");
    AppendUnsigned(hash, type.value);
    AppendUnsigned(hash, source.value);
    AppendUnsigned(hash, target.value);
    return {hash == 0 ? 1 : hash};
}

StaticDefinitionTypeId StableStaticDefinitionTypeId(
    std::string_view canonicalName
)
{
    return {HashText(
        "static_definition_type:",
        NormalizeMechanismSymbol(canonicalName)
    )};
}

StaticDefinitionId StableStaticDefinitionId(
    StaticDefinitionTypeId type,
    std::string_view canonicalName
)
{
    std::uint64_t hash = HashText(
        "static_definition:",
        NormalizeMechanismSymbol(canonicalName)
    );
    AppendUnsigned(hash, type.value);
    return {hash == 0 ? 1 : hash};
}

std::uint64_t StableOpaqueReferenceTypeId(
    std::string_view canonicalName
)
{
    return HashText(
        "opaque_reference_type:",
        NormalizeMechanismSymbol(canonicalName)
    );
}

MechanismSpawnDefinitionId StableMechanismSpawnDefinitionId(
    MechanismDefinitionId definition,
    std::string_view canonicalName
)
{
    std::uint64_t hash = HashText(
        "mechanism_spawn:",
        NormalizeMechanismSymbol(canonicalName)
    );
    AppendUnsigned(hash, definition.value);
    return {hash == 0 ? 1 : hash};
}

}
