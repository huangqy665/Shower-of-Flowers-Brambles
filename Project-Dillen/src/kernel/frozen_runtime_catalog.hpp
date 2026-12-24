#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "algorithm_registry.hpp"
#include "component_schema.hpp"
#include "context_program.hpp"
#include "entity_definition.hpp"
#include "mechanism_definition.hpp"
#include "mechanism_schema.hpp"
#include "mechanism_spawn_definition.hpp"
#include "package_lock.hpp"
#include "relation_definition.hpp"
#include "relation_schema.hpp"
#include "ruleset_fingerprint.hpp"
#include "runtime_capability_contract.hpp"
#include "source_lock.hpp"
#include "source_provenance.hpp"
#include "shared_mechanism_values.hpp"
#include "symbol_registry.hpp"
#include "static_definition.hpp"
#include "static_definition_schema.hpp"

namespace dillen::kernel {

inline constexpr std::string_view SymbolDomain(MechanismTypeId) noexcept
{
    return "mechanism_type:";
}
inline constexpr std::string_view SymbolDomain(MechanismDefinitionId) noexcept
{
    return "mechanism_definition:";
}
inline constexpr std::string_view SymbolDomain(MechanismSpawnDefinitionId) noexcept
{
    return "mechanism_spawn:";
}
inline constexpr std::string_view SymbolDomain(AlgorithmId) noexcept
{
    return "algorithm:";
}
inline constexpr std::string_view SymbolDomain(ContextProgramId) noexcept
{
    return "context_program.v1:";
}
inline constexpr std::string_view SymbolDomain(ContextEntryId) noexcept
{
    return "context_entry.v1:";
}
inline constexpr std::string_view SymbolDomain(ContextPredicateId) noexcept
{
    return "context_predicate.v1:";
}
inline constexpr std::string_view SymbolDomain(PackageId) noexcept
{
    return "package:";
}
inline constexpr std::string_view SymbolDomain(RulesetId) noexcept
{
    return "ruleset:";
}
inline constexpr std::string_view SymbolDomain(CapabilityId) noexcept
{
    return "capability:";
}
inline constexpr std::string_view SymbolDomain(AlgorithmEventTypeId) noexcept
{
    return "algorithm_event_type:";
}
inline constexpr std::string_view SymbolDomain(RngStreamId) noexcept
{
    return "rng_stream:";
}
inline constexpr std::string_view SymbolDomain(EntityTypeId) noexcept
{
    return "entity_type:";
}
inline constexpr std::string_view SymbolDomain(EntityDefinitionId) noexcept
{
    return "entity_definition:";
}
inline constexpr std::string_view SymbolDomain(ComponentTypeId) noexcept
{
    return "component_type:";
}
inline constexpr std::string_view SymbolDomain(RelationTypeId) noexcept
{
    return "relation_type:";
}
inline constexpr std::string_view SymbolDomain(RelationDefinitionId) noexcept
{
    return "relation_definition:";
}
inline constexpr std::string_view SymbolDomain(StaticDefinitionTypeId) noexcept
{
    return "static_definition_type:";
}
inline constexpr std::string_view SymbolDomain(StaticDefinitionId) noexcept
{
    return "static_definition:";
}
template <class Tag, class Underlying, Underlying Empty>
inline constexpr std::string_view SymbolDomain(
    StrongId<Tag, Underlying, Empty>
) noexcept
{
    return {};
}

struct CompiledMechanismLayout
{
    MechanismTypeId type;
    std::uint32_t schemaVersion = 0;
    std::vector<MechanismFieldSchema> fields;
    std::vector<MechanismRoleSchema> roles;
    std::map<std::string, MechanismFieldSlotId> fieldSlotsByName;
    std::map<std::string, MechanismRoleSlotId> roleSlotsByName;
};

struct CompiledMechanismDefinition
{
    MechanismDefinitionId id;
    MechanismTypeId type;
    std::uint32_t schemaVersion = 0;
    AlgorithmId algorithm;
    std::uint32_t algorithmVersion = 0;
    std::vector<MechanismValue> initialValues;
    std::vector<std::vector<MechanismReference>> initialRoles;
    // Resolved Capability Contracts this Definition's instances provide,
    // in stable (id, version) order.
    std::vector<CapabilityProvision> providedCapabilities;
};

struct CompiledComponentLayout
{
    ComponentTypeId type;
    std::uint32_t schemaVersion = 0;
    std::vector<MechanismFieldSchema> fields;
    std::map<std::string, ComponentFieldSlotId> fieldSlotsByName;
};

struct CompiledEntityComponentDefinition
{
    ComponentTypeId type;
    std::uint32_t schemaVersion = 0;
    SharedMechanismValues initialValues;
};

struct CompiledEntityDefinition
{
    EntityDefinitionId id;
    EntityTypeId type;
    std::vector<CompiledEntityComponentDefinition> components;
    bool instantiateInitially = true;
};

struct CompiledRelationLayout
{
    RelationTypeId type;
    std::uint32_t schemaVersion = 0;
    std::optional<EntityTypeId> sourceType;
    std::optional<EntityTypeId> targetType;
    bool allowSelf = false;
};

struct CompiledRelationDefinition
{
    RelationDefinitionId id;
    RelationTypeId type;
    std::uint32_t schemaVersion = 0;
    EntityDefinitionId source;
    EntityDefinitionId target;
};

struct CompiledMechanismSpawnDefinition
{
    MechanismSpawnDefinitionId id;
    MechanismDefinitionId definition;
    std::uint32_t count = 1;
    std::vector<MechanismValue> initialValues;
    std::vector<std::vector<MechanismReference>> initialRoles;
};

struct CompiledAlgorithmCapabilityBinding
{
    AlgorithmId algorithm;
    std::uint32_t algorithmVersion = 0;
    std::vector<CapabilityBindingSlotId> capabilities;
};

struct CompiledStaticDefinitionLayout
{
    StaticDefinitionTypeId type;
    std::uint32_t schemaVersion = 0;
    std::vector<StaticDefinitionFieldSchema> fields;
    std::map<std::string, StaticDefinitionFieldSlotId> fieldSlotsByName;
};

struct CompiledStaticDefinition
{
    StaticDefinitionId id;
    StaticDefinitionTypeId type;
    std::uint32_t schemaVersion = 0;
    std::vector<std::optional<MechanismValue>> values;
};

bool IsCandidateIndependent(const AlgorithmSemanticExpression& expression,
    AlgorithmContextSlotId slot);

struct StaticFieldEquality
{
    StaticDefinitionFieldSlotId slot;
    bool fieldOnLeft = true;
};

StaticFieldEquality StaticFilterEquality(const AlgorithmSemanticScope& scope,
    std::size_t index);

struct StaticFieldMatches
{
    StaticDefinitionFieldSlotId slot;
    const std::vector<std::uint32_t>* positions = nullptr;
    std::size_t begin = 0;
    std::size_t end = 0;
};

class WorkerPool;

class PreparedScriptLibrary
{
public:
    using Charge = std::function<bool(std::size_t)>;
    virtual ~PreparedScriptLibrary() = default;
    virtual bool Invoke(std::string_view entry, const MechanismValue& argument, MechanismValueKind kind,
        const Charge& charge, MechanismValue& result, std::string& diagnostic) const = 0;
    virtual bool InvokeIndexed(std::string_view entry, const MechanismValue::Object& frames, MechanismValueKind kind,
        const WorkerPool* workers, std::uint64_t remaining, const Charge& charge,
        MechanismValue& result, std::string& diagnostic) const = 0;
};

class FrozenRuntimeCatalog
{
public:
    const PreparedScriptLibrary* Scripts() const noexcept { return scripts_.get(); }
    const MechanismValue* ContextIdentities(const std::string& name) const noexcept
    {
        const auto found = contextIdentities_.find(name);
        return found == contextIdentities_.end() ? nullptr : &found->second;
    }
    bool IsFrozen() const noexcept;
    const CompiledContextProgram* FindContextProgram(ContextProgramId id) const;
    std::size_t ContextProgramCount() const noexcept;
    RulesetId ActiveRuleset() const noexcept;
    std::uint32_t ActiveRulesetVersion() const noexcept;
    const std::vector<AppliedRulesetExtension>& RulesetExtensions()
        const noexcept;
    RulesetFingerprint Fingerprint() const noexcept;
    const PackageLock& LockedPackages() const noexcept;
    const SourceLock& LockedSources() const noexcept;
    const source::SourceMap& SourceProvenance() const noexcept;
    // Every canonical name this Ruleset declared, keyed by the id it minted.
    //
    // The catalog otherwise carries no names at all -- that is the point of
    // compiling -- so without this the engine cannot say what any id IS once
    // a world is running. A runtime fault, a save that fails validation and
    // a desync report can all name a symbol now instead of printing 64 bits.
    const hash_register::SymbolRegistry& Symbols() const noexcept;

    // The symbol behind an id, or its hexadecimal form when there is none.
    //
    // For diagnostics, and the reason the symbol table exists. A save that
    // fails to load, a Package that fails to verify and a desync report can
    // all name what they are talking about instead of printing 64 bits.
    //
    // Takes any StrongId so a caller writes `catalog.Describe(record.type)`
    // rather than reaching through Symbols() and remembering `.value` --
    // which matters because the ids a diagnostic holds are exactly the ones
    // whose `.value` is meaningless to a reader.
    template <class Tag, class Underlying, Underlying Empty>
    std::string Describe(StrongId<Tag, Underlying, Empty> id) const
    {
        return symbols_.Describe(
            SymbolDomain(id),
            static_cast<std::uint64_t>(id.value));
    }
    std::size_t LayoutCount() const noexcept;
    std::size_t DefinitionCount() const noexcept;
    std::size_t AlgorithmCount() const noexcept;
    bool HasAlgorithmEntryPoint(AlgorithmEntryPoint entry) const noexcept;
    std::size_t ComponentLayoutCount() const noexcept;
    std::size_t EntityDefinitionCount() const noexcept;
    std::size_t RelationLayoutCount() const noexcept;
    std::size_t RelationDefinitionCount() const noexcept;
    std::size_t SpawnDefinitionCount() const noexcept;
    std::size_t CapabilityCount() const noexcept;
    std::size_t AlgorithmProgramCount() const noexcept;
    std::size_t ControlledScriptProgramCount() const noexcept;
    std::size_t StaticDefinitionLayoutCount() const noexcept;
    std::size_t StaticDefinitionCount() const noexcept;
    const std::vector<CompiledMechanismDefinition>& Definitions()
        const noexcept;
    const std::vector<CompiledEntityDefinition>& EntityDefinitions()
        const noexcept;
    const std::vector<CompiledRelationDefinition>& RelationDefinitions()
        const noexcept;
    const std::vector<CompiledMechanismSpawnDefinition>& SpawnDefinitions()
        const noexcept;
    const std::vector<CompiledStaticDefinition>& StaticDefinitions()
        const noexcept;

    const CompiledMechanismLayout* FindLayout(
        MechanismTypeId type,
        std::uint32_t schemaVersion
    ) const;
    const CompiledMechanismLayout* FindLayout(MechanismTypeId type) const;
    const CompiledMechanismDefinition* FindDefinition(
        MechanismDefinitionId definition
    ) const;
    const AlgorithmDescriptor* FindAlgorithm(
        AlgorithmId algorithm,
        std::uint32_t version
    ) const;
    const CompiledAlgorithmProgram* FindAlgorithmProgram(
        MechanismDefinitionId definition
    ) const;
    const CompiledControlledScriptProgram* FindControlledScriptProgram(
        MechanismDefinitionId definition
    ) const;
    const RuntimeCapabilityContract* FindCapability(
        CapabilityId capability,
        std::uint32_t version
    ) const;
    const RuntimeCapabilityContract* FindCapability(
        CapabilityBindingSlotId slot
    ) const;
    const std::vector<CapabilityBindingSlotId>& AlgorithmCapabilities(
        AlgorithmId algorithm,
        std::uint32_t version
    ) const;
    const CompiledComponentLayout* FindComponentLayout(
        ComponentTypeId type,
        std::uint32_t schemaVersion
    ) const;
    const CompiledComponentLayout* FindComponentLayout(
        ComponentTypeId type
    ) const;
    const CompiledEntityDefinition* FindEntityDefinition(
        EntityDefinitionId definition
    ) const;
    const CompiledRelationLayout* FindRelationLayout(
        RelationTypeId type,
        std::uint32_t schemaVersion
    ) const;
    const CompiledRelationLayout* FindRelationLayout(
        RelationTypeId type
    ) const;
    const CompiledRelationDefinition* FindRelationDefinition(
        RelationDefinitionId definition
    ) const;
    const CompiledMechanismSpawnDefinition* FindSpawnDefinition(
        MechanismSpawnDefinitionId spawn
    ) const;
    const CompiledStaticDefinitionLayout* FindStaticDefinitionLayout(
        StaticDefinitionTypeId type,
        std::uint32_t schemaVersion
    ) const;
    const CompiledStaticDefinitionLayout* FindStaticDefinitionLayout(
        StaticDefinitionTypeId type
    ) const;
    const CompiledStaticDefinition* FindStaticDefinition(
        StaticDefinitionId definition
    ) const;
    // Positions in StaticDefinitions() of every Definition of one type, in
    // the same ascending id order a filtered walk of that table yields. A
    // derived index: it is rebuilt with the others and carries no content of
    // its own, so the catalog fingerprint is unaffected.
    const std::vector<std::size_t>& StaticDefinitionIndexesOfType(
        StaticDefinitionTypeId type
    ) const;
    std::optional<StaticFieldMatches> FindStaticFieldMatches(
        StaticDefinitionTypeId type,
        StaticDefinitionFieldSlotId slot,
        const MechanismValue& value,
        const StaticFieldMatches* prefix = nullptr
    ) const;
    std::optional<MechanismFieldSlotId> ResolveFieldSlot(
        MechanismTypeId type,
        std::uint32_t schemaVersion,
        std::string_view name
    ) const;
    std::optional<MechanismRoleSlotId> ResolveRoleSlot(
        MechanismTypeId type,
        std::uint32_t schemaVersion,
        std::string_view name
    ) const;
    std::optional<MechanismFieldSlotId> ResolveDefinitionFieldSlot(
        MechanismDefinitionId definition,
        std::string_view name
    ) const;
    std::optional<ComponentFieldSlotId> ResolveComponentFieldSlot(
        ComponentTypeId type,
        std::uint32_t schemaVersion,
        std::string_view name
    ) const;
    std::optional<StaticDefinitionFieldSlotId>
    ResolveStaticDefinitionFieldSlot(
        StaticDefinitionId definition,
        std::string_view name
    ) const;
    const MechanismValue* FindStaticDefinitionValue(
        StaticDefinitionId definition,
        StaticDefinitionFieldSlotId slot
    ) const;
    std::string_view FieldName(
        MechanismTypeId type,
        std::uint32_t schemaVersion,
        MechanismFieldSlotId slot
    ) const;

private:
    friend class RuntimeCompiler;
    friend struct InitializationAccess;
    friend class RuntimeCatalogMemoryInspector;

    // Every index from its table. The compiler calls the per-table forms
    // below, each right after the step that writes that table.
    void RebuildIndexes();
    void RebuildMechanismLayoutIndex();
    void RebuildMechanismDefinitionIndex();
    void RebuildComponentLayoutIndex();
    void RebuildEntityDefinitionIndex();
    void RebuildRelationLayoutIndex();
    void RebuildRelationDefinitionIndex();
    void RebuildSpawnDefinitionIndex();
    void RebuildAlgorithmIndex();
    void RebuildAlgorithmProgramIndex();
    void RebuildControlledScriptProgramIndex();
    void RebuildCapabilityIndex();
    void RebuildAlgorithmCapabilityIndex();
    void RebuildStaticDefinitionLayoutIndex();
    void RebuildStaticDefinitionIndexes();
    void RebuildStaticFieldIndexes();

    RulesetId ruleset_;
    std::uint32_t rulesetVersion_ = 0;
    std::vector<AppliedRulesetExtension> rulesetExtensions_;
    RulesetFingerprint fingerprint_;
    PackageLock packageLock_;
    SourceLock sourceLock_;
    std::shared_ptr<const PreparedScriptLibrary> scripts_;
    source::SourceMap sourceMap_;
    hash_register::SymbolRegistry symbols_;
    std::vector<CompiledMechanismLayout> layouts_;
    std::vector<CompiledMechanismDefinition> definitions_;
    std::vector<CompiledComponentLayout> componentLayouts_;
    std::vector<CompiledEntityDefinition> entityDefinitions_;
    std::vector<CompiledRelationLayout> relationLayouts_;
    std::vector<CompiledRelationDefinition> relationDefinitions_;
    std::vector<CompiledMechanismSpawnDefinition> spawnDefinitions_;
    std::vector<AlgorithmDescriptor> algorithms_;
    std::map<ContextProgramId, CompiledContextProgram> contextPrograms_;
    std::map<std::string, MechanismValue> contextIdentities_;
    std::vector<std::string> requiredScriptEntries_;
    bool usesScriptMap_ = false;
    std::vector<CompiledAlgorithmProgram> algorithmPrograms_;
    std::vector<CompiledControlledScriptProgram> controlledScriptPrograms_;
    std::vector<RuntimeCapabilityContract> capabilities_;
    std::vector<CompiledAlgorithmCapabilityBinding>
        algorithmCapabilityBindings_;
    std::vector<CompiledStaticDefinitionLayout> staticDefinitionLayouts_;
    std::vector<CompiledStaticDefinition> staticDefinitions_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t>
        layoutIndex_;
    std::map<std::uint64_t, std::size_t> definitionIndex_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t>
        componentLayoutIndex_;
    std::map<std::uint64_t, std::size_t> entityDefinitionIndex_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t>
        relationLayoutIndex_;
    std::map<std::uint64_t, std::size_t> relationDefinitionIndex_;
    std::map<std::uint64_t, std::size_t> spawnDefinitionIndex_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t>
        algorithmIndex_;
    std::map<std::uint64_t, std::size_t> algorithmProgramIndex_;
    std::map<std::uint64_t, std::size_t> controlledScriptProgramIndex_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t>
        capabilityIndex_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t>
        algorithmCapabilityIndex_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t>
        staticDefinitionLayoutIndex_;
    std::map<std::uint64_t, std::size_t> staticDefinitionIndex_;
    std::map<std::uint64_t, std::vector<std::size_t>> staticDefinitionTypeIndex_;
    struct StaticFieldColumn
    {
        MechanismValueKind kind = MechanismValueKind::Null;
        std::vector<std::uint32_t> positions;
    };
    struct StaticFieldIndex
    {
        StaticFieldColumn first;
        std::map<StaticDefinitionFieldSlotId, StaticFieldColumn> next;
    };
    std::map<std::pair<StaticDefinitionTypeId, StaticDefinitionFieldSlotId>,
        StaticFieldIndex> staticFieldIndexes_;
    bool frozen_ = false;
};

}
