// Every stable identity the engine mints, pinned to its exact value.
//
// This exists before the hash register does, and that order is the whole
// point. `Stable*Id` values are written into save files -- runtime_save_codec
// emits `writer.U64(id.value)` -- so the hash that produces them is a FROZEN,
// PERSISTED CONTRACT. Moving five re-implementations of that hash into one
// module is a refactor worth doing; doing it without a value-for-value record
// of what the engine produces today is how a refactor silently invalidates
// every save in existence.
//
// So: no capture mode, no environment variable that regenerates this table.
// A number here changes only by a person editing it, and the reason to is a
// deliberate decision that saves from before the change are no longer
// loadable. The map mode golden has a capture flag because recomputing a
// palette is cheap and reversible; recomputing these is neither.
//
// Two closures are covered, and they are kept apart here because the
// codebase keeps them apart:
//
//   - KERNEL identity is inside the determinism closure. It is in saves.
//   - PRESENTATION identity is outside it. A skin may change without a save
//     noticing, so these values may move.
//
// Beyond the pinned numbers the probe asserts the PROPERTIES those numbers
// are supposed to have -- domain separation, the zero guard, sensitivity to
// every argument. A table of constants alone would still pass if the hash
// were replaced by one that returns a different constant per call site.
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "mechanism_ids.hpp"

#if DILLEN_GOLDEN_PRESENTATION
#include "frozen_presentation_catalog.hpp"
#include "presentation_schema.hpp"
#endif

namespace {

using namespace dillen;

int failures = 0;
int pinned = 0;
bool sawMismatch = false;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "stable identity: " << what << '\n';
        ++failures;
    }
}

// Asserts one identity against its recorded value.
//
// On a mismatch it prints the line in paste-ready form. That is for the ONE
// legitimate case -- a deliberate, recorded change to what the engine mints --
// and it deliberately still fails: the number goes into this file by hand,
// not by a flag somebody can set in CI.
void Pin(const char* label, std::uint64_t actual, std::uint64_t expected)
{
    ++pinned;
    if (actual == expected)
    {
        return;
    }
    ++failures;
    sawMismatch = true;
    char line[160];
    std::snprintf(
        line,
        sizeof(line),
        "    {\"%s\", 0x%016llXULL},",
        label,
        static_cast<unsigned long long>(actual)
    );
    std::cerr << "stable identity: '" << label << "' moved\n"
              << "      recorded " << expected << ", now " << actual << '\n'
              << "      " << line << '\n';
}

}

int main()
{
    using namespace dillen::kernel;

    // --- the kernel closure: these values are in save files ---------------
    const MechanismTypeId mechanismType =
        StableMechanismTypeId("dillen.golden.mechanism");
    const MechanismDefinitionId mechanismDefinition =
        StableMechanismDefinitionId(
            mechanismType, "dillen.golden.mechanism.main");
    const EntityTypeId entityType =
        StableEntityTypeId("dillen.golden.entity");
    const EntityDefinitionId entityDefinition =
        StableEntityDefinitionId(entityType, "dillen.golden.entity.alpha");
    const EntityDefinitionId otherEntityDefinition =
        StableEntityDefinitionId(entityType, "dillen.golden.entity.beta");
    const RelationTypeId relationType =
        StableRelationTypeId("dillen.golden.relation");
    const StaticDefinitionTypeId staticType =
        StableStaticDefinitionTypeId("dillen.golden.static");

    Pin("mechanism_type",
        mechanismType.value,
        0x77AB21CD462B16D5ULL);
    Pin("mechanism_definition",
        mechanismDefinition.value,
        0x36A5A52AE0C7ACCDULL);
    Pin("mechanism_instance_0",
        StableMechanismInstanceId(mechanismDefinition, 0).value,
        0xC0A01943C1C439EBULL);
    Pin("mechanism_instance_7",
        StableMechanismInstanceId(mechanismDefinition, 7).value,
        0xDF9AE04CCCB3840CULL);
    Pin("mechanism_spawn",
        StableMechanismSpawnDefinitionId(
            mechanismDefinition, "dillen.golden.spawn").value,
        0x0EA7917F1D12CD1EULL);
    Pin("algorithm",
        StableAlgorithmId("dillen.golden.algorithm").value,
        0x93BC74137F9EC5EAULL);
    Pin("context_program_v1", StableContextProgramId("editor::reset").value,
        0x169781C7CF4F5C44ULL);
    Pin("context_entry_v1",
        StableContextEntryId(StableContextProgramId("editor::reset"), "explicit").value,
        0xFE685E2D866998ABULL);
    Pin("context_predicate_v1",
        StableContextPredicateId(StableContextProgramId("editor::reset"), "available").value,
        0xE41737AB151BF467ULL);
    Check(StableContextPredicateId(StableContextProgramId("editor::reset"), "available")
        != StableContextPredicateId(StableContextProgramId("editor::other"), "available"),
        "context predicate identity must be scoped to its program");
    Check(StableContextPredicateId(StableContextProgramId("editor::reset"), "available").value
        != StableContextEntryId(StableContextProgramId("editor::reset"), "available").value,
        "context predicate and entry identity domains must be separate");
    Check(StableContextPredicateId(StableContextProgramId("editor::reset"), "available")
        != StableContextPredicateId(StableContextProgramId("editor::reset"), "Available"),
        "context predicate identity must preserve declared case");
    Check(StableContextProgramId("editor::reset") != StableContextProgramId("editor::Reset"),
        "context program identity must preserve authored case");
    Check(StableContextEntryId(StableContextProgramId("editor::reset"), "explicit")
        != StableContextEntryId(StableContextProgramId("editor::other"), "explicit"),
        "context entry identity must be scoped to its program");
    Pin("package",
        StablePackageId("dillen.golden.package").value,
        0x3BDC0F9A29740519ULL);
    Pin("ruleset",
        StableRulesetId("dillen.golden.ruleset").value,
        0xC3F46CDEE2134909ULL);
    Pin("capability",
        StableCapabilityId("dillen.golden.capability").value,
        0x9325C2A04EF4AA59ULL);
    Pin("algorithm_event",
        StableAlgorithmEventTypeId("dillen.golden.event").value,
        0x24E7FF19AFD7D8E9ULL);
    Pin("capability_delivery_event",
        CapabilityDeliveryEventType("dillen.golden.capability").value,
        0x0C9EFAB4DA1ECEEFULL);
    Pin("context_call_event_v1", ContextCallEventType().value,
        0x4DBDCBB1393151A8ULL);
    Pin("rng_stream",
        StableRngStreamId("dillen.golden.rng").value,
        0x9A2375D3DC4DC2D9ULL);
    Pin("entity_type",
        entityType.value,
        0x0B15F44F72BF7C5FULL);
    Pin("entity_definition",
        entityDefinition.value,
        0xB1A12A9C21AFCBFCULL);
    Pin("entity_0",
        StableEntityId(entityDefinition).value,
        0x6530C2444BBDAB96ULL);
    Pin("entity_3",
        StableEntityId(entityDefinition, 3).value,
        0x4635FB3B40CE6175ULL);
    Pin("component_type",
        StableComponentTypeId("dillen.golden.component").value,
        0xE1D6EA713C609469ULL);
    Pin("relation_type",
        relationType.value,
        0x3C6867007801603FULL);
    Pin("relation_definition",
        StableRelationDefinitionId(
            relationType, "dillen.golden.relation.edge").value,
        0x96E07EC91C7E5BEFULL);
    Pin("relation",
        StableRelationId(
            relationType,
            StableEntityId(entityDefinition),
            StableEntityId(otherEntityDefinition)).value,
        0x501B7CD5C64496CFULL);
    Pin("static_definition_type",
        staticType.value,
        0x9615117A6633D269ULL);
    Pin("static_definition",
        StableStaticDefinitionId(
            staticType, "dillen.golden.static.one").value,
        0x523D22680188DB1AULL);

    // --- the properties those numbers are supposed to have ----------------
    //
    // Constants alone would pass against a hash replaced by "return a
    // different number per call site". These say what the numbers MEAN.
    {
        // One name, every name-keyed domain. All must differ: the domain
        // prefix is the only thing keeping an Entity type and a Component
        // type with the same canonical name from being the same 64 bits.
        const std::string shared = "dillen.golden.shared";
        const std::vector<std::pair<const char*, std::uint64_t>> domains{
            {"mechanism_type", StableMechanismTypeId(shared).value},
            {"algorithm", StableAlgorithmId(shared).value},
            {"package", StablePackageId(shared).value},
            {"ruleset", StableRulesetId(shared).value},
            {"capability", StableCapabilityId(shared).value},
            {"algorithm_event", StableAlgorithmEventTypeId(shared).value},
            {"capability_delivery", CapabilityDeliveryEventType(shared).value},
            {"rng_stream", StableRngStreamId(shared).value},
            {"entity_type", StableEntityTypeId(shared).value},
            {"component_type", StableComponentTypeId(shared).value},
            {"relation_type", StableRelationTypeId(shared).value},
            {"static_type", StableStaticDefinitionTypeId(shared).value},
        };
        std::set<std::uint64_t> seen;
        for (const auto& domain : domains)
        {
            Check(seen.insert(domain.second).second,
                std::string("domain '") + domain.first
                    + "' shares a value with another domain for the same "
                      "name -- the domain prefix is not separating them");
            Check(domain.second != 0,
                std::string("domain '") + domain.first
                    + "' minted the empty id, which operator bool reports as "
                      "unset");
        }
    }
    {
        // Every argument has to move the answer. A composite id that ignored
        // one of its parts would alias two different things, and nothing
        // downstream could tell.
        Check(StableMechanismDefinitionId(mechanismType, "a").value
                != StableMechanismDefinitionId(mechanismType, "b").value,
            "a Mechanism Definition id ignores its name");
        Check(StableMechanismDefinitionId(
                  StableMechanismTypeId("t1"), "a").value
                != StableMechanismDefinitionId(
                    StableMechanismTypeId("t2"), "a").value,
            "a Mechanism Definition id ignores its type");
        Check(StableMechanismInstanceId(mechanismDefinition, 0).value
                != StableMechanismInstanceId(mechanismDefinition, 1).value,
            "a Mechanism Instance id ignores its creation ordinal");
        Check(StableEntityId(entityDefinition, 0).value
                != StableEntityId(entityDefinition, 1).value,
            "an Entity id ignores its creation ordinal");
        Check(StableRelationId(relationType,
                  StableEntityId(entityDefinition),
                  StableEntityId(otherEntityDefinition)).value
                != StableRelationId(relationType,
                    StableEntityId(otherEntityDefinition),
                    StableEntityId(entityDefinition)).value,
            "a Relation id is the same in both directions, so an edge and "
            "its reverse are one thing");
    }
    {
        // Normalisation is part of the identity: two spellings that normalise
        // to one symbol must mint one id.
        Check(NormalizeMechanismSymbol("Dillen\\Golden\\Mechanism")
                == "dillen/golden/mechanism",
            "symbol normalisation no longer folds case and separators");
        Check(StableMechanismTypeId(
                  NormalizeMechanismSymbol("Dillen.Golden")).value
                == StableMechanismTypeId("dillen.golden").value,
            "a normalised spelling mints a different id than its normal form");
    }

#if DILLEN_GOLDEN_PRESENTATION
    // --- the presentation closure: outside the determinism closure --------
    //
    // These reach no save, so they are free to move -- and they are expected
    // to, once presentation's two local hashes gain a domain tag of their
    // own. The values are recorded anyway, because "free to move" is not the
    // same as "moves without anybody deciding".
    Pin("presentation_view",
        presentation::StablePresentationViewId("dillen.golden.view").value,
        0x861E3CD18FB67F29ULL);
    Pin("control_kind",
        presentation::StableControlKindId("dillen.golden.control").value,
        0x9872847B68BFDCD0ULL);
    // FLIPPED, deliberately, when presentation's two hashes moved into the
    // hash register and gained domain tags of their own.
    //
    // It used to assert these were EQUAL, because they were: the file said
    // its hash was "local to presentation, not the one the simulation uses"
    // while being byte-for-byte the simulation's hash with the domain prefix
    // deleted -- separate from the simulation by accident, and not separate
    // from presentation's other domain at all. A view and a control kind
    // sharing a name shared 64 bits.
    Check(presentation::StablePresentationViewId("same").value
            != presentation::StableControlKindId("same").value,
        "a presentation view and a control kind of the same name share an id "
        "again");
#endif

    if (failures != 0)
    {
        if (sawMismatch)
        {
            std::cerr
                << "\nstable identity: a recorded value moved.\n"
                   "  These numbers are written into save files. If this was "
                   "not deliberate, the change that moved them breaks every "
                   "existing save and should be reverted.\n"
                   "  If it WAS deliberate, paste the lines above into this "
                   "probe by hand -- there is no capture flag, on purpose.\n";
        }
        std::cerr << "stable identity: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "stable identity: passed (" << pinned
              << " identities pinned to their exact values)\n";
    return 0;
}
