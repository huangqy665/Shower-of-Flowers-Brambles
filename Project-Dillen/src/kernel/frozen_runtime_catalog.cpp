#include "frozen_runtime_catalog.hpp"

namespace dillen::kernel {

const CompiledContextProgram* FrozenRuntimeCatalog::FindContextProgram(ContextProgramId id) const
{
    const auto found = contextPrograms_.find(id);
    return found == contextPrograms_.end() ? nullptr : &found->second;
}

std::size_t FrozenRuntimeCatalog::ContextProgramCount() const noexcept
{
    return contextPrograms_.size();
}

bool FrozenRuntimeCatalog::IsFrozen() const noexcept
{
    return frozen_;
}

RulesetId FrozenRuntimeCatalog::ActiveRuleset() const noexcept
{
    return ruleset_;
}

std::uint32_t FrozenRuntimeCatalog::ActiveRulesetVersion() const noexcept
{
    return rulesetVersion_;
}

const std::vector<AppliedRulesetExtension>&
FrozenRuntimeCatalog::RulesetExtensions() const noexcept
{
    return rulesetExtensions_;
}

RulesetFingerprint FrozenRuntimeCatalog::Fingerprint() const noexcept
{
    return fingerprint_;
}

const PackageLock& FrozenRuntimeCatalog::LockedPackages() const noexcept
{
    return packageLock_;
}

const SourceLock& FrozenRuntimeCatalog::LockedSources() const noexcept
{
    return sourceLock_;
}

const source::SourceMap& FrozenRuntimeCatalog::SourceProvenance() const noexcept
{
    return sourceMap_;
}

const hash_register::SymbolRegistry&
FrozenRuntimeCatalog::Symbols() const noexcept
{
    return symbols_;
}

std::size_t FrozenRuntimeCatalog::LayoutCount() const noexcept
{
    return layouts_.size();
}

std::size_t FrozenRuntimeCatalog::DefinitionCount() const noexcept
{
    return definitions_.size();
}

std::size_t FrozenRuntimeCatalog::AlgorithmCount() const noexcept
{
    return algorithms_.size();
}

bool FrozenRuntimeCatalog::HasAlgorithmEntryPoint(AlgorithmEntryPoint entry) const noexcept
{
    for (const auto& algorithm : algorithms_)
        if (kernel::HasAlgorithmEntryPoint(algorithm.entryPoints, entry)) return true;
    return false;
}

std::size_t FrozenRuntimeCatalog::ComponentLayoutCount() const noexcept
{
    return componentLayouts_.size();
}

std::size_t FrozenRuntimeCatalog::EntityDefinitionCount() const noexcept
{
    return entityDefinitions_.size();
}

std::size_t FrozenRuntimeCatalog::RelationLayoutCount() const noexcept
{
    return relationLayouts_.size();
}

std::size_t FrozenRuntimeCatalog::RelationDefinitionCount() const noexcept
{
    return relationDefinitions_.size();
}

std::size_t FrozenRuntimeCatalog::SpawnDefinitionCount() const noexcept
{
    return spawnDefinitions_.size();
}

std::size_t FrozenRuntimeCatalog::CapabilityCount() const noexcept
{
    return capabilities_.size();
}

std::size_t FrozenRuntimeCatalog::AlgorithmProgramCount() const noexcept
{
    return algorithmPrograms_.size();
}

std::size_t FrozenRuntimeCatalog::ControlledScriptProgramCount() const noexcept
{
    return controlledScriptPrograms_.size();
}

std::size_t FrozenRuntimeCatalog::StaticDefinitionLayoutCount() const noexcept
{
    return staticDefinitionLayouts_.size();
}

std::size_t FrozenRuntimeCatalog::StaticDefinitionCount() const noexcept
{
    return staticDefinitions_.size();
}

const std::vector<CompiledMechanismDefinition>&
FrozenRuntimeCatalog::Definitions() const noexcept
{
    return definitions_;
}

const std::vector<CompiledEntityDefinition>&
FrozenRuntimeCatalog::EntityDefinitions() const noexcept
{
    return entityDefinitions_;
}

const std::vector<CompiledRelationDefinition>&
FrozenRuntimeCatalog::RelationDefinitions() const noexcept
{
    return relationDefinitions_;
}

const std::vector<CompiledMechanismSpawnDefinition>&
FrozenRuntimeCatalog::SpawnDefinitions() const noexcept
{
    return spawnDefinitions_;
}

const std::vector<CompiledStaticDefinition>&
FrozenRuntimeCatalog::StaticDefinitions() const noexcept
{
    return staticDefinitions_;
}

const CompiledMechanismLayout* FrozenRuntimeCatalog::FindLayout(
    MechanismTypeId type,
    std::uint32_t schemaVersion
) const
{
    const auto iterator = layoutIndex_.find({type.value, schemaVersion});
    return iterator == layoutIndex_.end()
        ? nullptr
        : &layouts_[iterator->second];
}

const CompiledMechanismLayout* FrozenRuntimeCatalog::FindLayout(
    MechanismTypeId type
) const
{
    for (const CompiledMechanismLayout& layout : layouts_)
    {
        if (layout.type == type) return &layout;
    }
    return nullptr;
}

const CompiledMechanismDefinition* FrozenRuntimeCatalog::FindDefinition(
    MechanismDefinitionId definition
) const
{
    const auto iterator = definitionIndex_.find(definition.value);
    return iterator == definitionIndex_.end()
        ? nullptr
        : &definitions_[iterator->second];
}

const AlgorithmDescriptor* FrozenRuntimeCatalog::FindAlgorithm(
    AlgorithmId algorithm,
    std::uint32_t version
) const
{
    const auto iterator = algorithmIndex_.find({algorithm.value, version});
    return iterator == algorithmIndex_.end()
        ? nullptr
        : &algorithms_[iterator->second];
}

const CompiledAlgorithmProgram* FrozenRuntimeCatalog::FindAlgorithmProgram(
    MechanismDefinitionId definition
) const
{
    const auto iterator = algorithmProgramIndex_.find(definition.value);
    return iterator == algorithmProgramIndex_.end()
        ? nullptr
        : &algorithmPrograms_[iterator->second];
}

const CompiledControlledScriptProgram*
FrozenRuntimeCatalog::FindControlledScriptProgram(
    MechanismDefinitionId definition
) const
{
    const auto iterator = controlledScriptProgramIndex_.find(
        definition.value
    );
    return iterator == controlledScriptProgramIndex_.end()
        ? nullptr
        : &controlledScriptPrograms_[iterator->second];
}

const RuntimeCapabilityContract* FrozenRuntimeCatalog::FindCapability(
    CapabilityId capability,
    std::uint32_t version
) const
{
    const auto iterator = capabilityIndex_.find({capability.value, version});
    return iterator == capabilityIndex_.end()
        ? nullptr
        : &capabilities_[iterator->second];
}

const RuntimeCapabilityContract* FrozenRuntimeCatalog::FindCapability(
    CapabilityBindingSlotId slot
) const
{
    return slot && slot.value < capabilities_.size()
        ? &capabilities_[slot.value]
        : nullptr;
}

const std::vector<CapabilityBindingSlotId>&
FrozenRuntimeCatalog::AlgorithmCapabilities(
    AlgorithmId algorithm,
    std::uint32_t version
) const
{
    static const std::vector<CapabilityBindingSlotId> empty;
    const auto iterator = algorithmCapabilityIndex_.find({
        algorithm.value,
        version
    });
    return iterator == algorithmCapabilityIndex_.end()
        ? empty
        : algorithmCapabilityBindings_[iterator->second].capabilities;
}

const CompiledComponentLayout* FrozenRuntimeCatalog::FindComponentLayout(
    ComponentTypeId type,
    std::uint32_t schemaVersion
) const
{
    const auto iterator = componentLayoutIndex_.find({
        type.value,
        schemaVersion
    });
    return iterator == componentLayoutIndex_.end()
        ? nullptr
        : &componentLayouts_[iterator->second];
}

const CompiledComponentLayout* FrozenRuntimeCatalog::FindComponentLayout(
    ComponentTypeId type
) const
{
    for (const CompiledComponentLayout& layout : componentLayouts_)
    {
        if (layout.type == type) return &layout;
    }
    return nullptr;
}

const CompiledEntityDefinition* FrozenRuntimeCatalog::FindEntityDefinition(
    EntityDefinitionId definition
) const
{
    const auto iterator = entityDefinitionIndex_.find(definition.value);
    return iterator == entityDefinitionIndex_.end()
        ? nullptr
        : &entityDefinitions_[iterator->second];
}

const CompiledRelationLayout* FrozenRuntimeCatalog::FindRelationLayout(
    RelationTypeId type,
    std::uint32_t schemaVersion
) const
{
    const auto iterator = relationLayoutIndex_.find({
        type.value,
        schemaVersion
    });
    return iterator == relationLayoutIndex_.end()
        ? nullptr
        : &relationLayouts_[iterator->second];
}

const CompiledRelationLayout* FrozenRuntimeCatalog::FindRelationLayout(
    RelationTypeId type
) const
{
    const CompiledRelationLayout* result = nullptr;
    for (const CompiledRelationLayout& layout : relationLayouts_)
    {
        if (layout.type == type
            && (result == nullptr
                || result->schemaVersion < layout.schemaVersion))
        {
            result = &layout;
        }
    }
    return result;
}

const CompiledRelationDefinition*
FrozenRuntimeCatalog::FindRelationDefinition(
    RelationDefinitionId definition
) const
{
    const auto iterator = relationDefinitionIndex_.find(definition.value);
    return iterator == relationDefinitionIndex_.end()
        ? nullptr
        : &relationDefinitions_[iterator->second];
}

const CompiledMechanismSpawnDefinition*
FrozenRuntimeCatalog::FindSpawnDefinition(
    MechanismSpawnDefinitionId spawn
) const
{
    const auto iterator = spawnDefinitionIndex_.find(spawn.value);
    return iterator == spawnDefinitionIndex_.end()
        ? nullptr
        : &spawnDefinitions_[iterator->second];
}

const CompiledStaticDefinitionLayout*
FrozenRuntimeCatalog::FindStaticDefinitionLayout(
    StaticDefinitionTypeId type,
    std::uint32_t schemaVersion
) const
{
    const auto iterator = staticDefinitionLayoutIndex_.find({
        type.value,
        schemaVersion
    });
    return iterator == staticDefinitionLayoutIndex_.end()
        ? nullptr
        : &staticDefinitionLayouts_[iterator->second];
}

const CompiledStaticDefinitionLayout*
FrozenRuntimeCatalog::FindStaticDefinitionLayout(
    StaticDefinitionTypeId type
) const
{
    for (const CompiledStaticDefinitionLayout& layout
        : staticDefinitionLayouts_)
    {
        if (layout.type == type) return &layout;
    }
    return nullptr;
}

const CompiledStaticDefinition* FrozenRuntimeCatalog::FindStaticDefinition(
    StaticDefinitionId definition
) const
{
    const auto iterator = staticDefinitionIndex_.find(definition.value);
    return iterator == staticDefinitionIndex_.end()
        ? nullptr
        : &staticDefinitions_[iterator->second];
}

const std::vector<std::size_t>&
FrozenRuntimeCatalog::StaticDefinitionIndexesOfType(
    StaticDefinitionTypeId type
) const
{
    static const std::vector<std::size_t> empty;
    const auto iterator = staticDefinitionTypeIndex_.find(type.value);
    return iterator == staticDefinitionTypeIndex_.end()
        ? empty
        : iterator->second;
}

std::optional<MechanismFieldSlotId> FrozenRuntimeCatalog::ResolveFieldSlot(
    MechanismTypeId type,
    std::uint32_t schemaVersion,
    std::string_view name
) const
{
    const CompiledMechanismLayout* layout = FindLayout(
        type,
        schemaVersion
    );
    if (layout == nullptr)
    {
        return std::nullopt;
    }
    const auto iterator = layout->fieldSlotsByName.find(std::string(name));
    return iterator == layout->fieldSlotsByName.end()
        ? std::nullopt
        : std::optional<MechanismFieldSlotId>(iterator->second);
}

std::optional<MechanismRoleSlotId> FrozenRuntimeCatalog::ResolveRoleSlot(
    MechanismTypeId type,
    std::uint32_t schemaVersion,
    std::string_view name
) const
{
    const CompiledMechanismLayout* layout = FindLayout(
        type,
        schemaVersion
    );
    if (layout == nullptr)
    {
        return std::nullopt;
    }
    const auto iterator = layout->roleSlotsByName.find(std::string(name));
    return iterator == layout->roleSlotsByName.end()
        ? std::nullopt
        : std::optional<MechanismRoleSlotId>(iterator->second);
}

std::optional<MechanismFieldSlotId>
FrozenRuntimeCatalog::ResolveDefinitionFieldSlot(
    MechanismDefinitionId definition,
    std::string_view name
) const
{
    const CompiledMechanismDefinition* compiled = FindDefinition(definition);
    return compiled == nullptr
        ? std::nullopt
        : ResolveFieldSlot(
            compiled->type,
            compiled->schemaVersion,
            name
        );
}

std::optional<ComponentFieldSlotId>
FrozenRuntimeCatalog::ResolveComponentFieldSlot(
    ComponentTypeId type,
    std::uint32_t schemaVersion,
    std::string_view name
) const
{
    const CompiledComponentLayout* layout = FindComponentLayout(
        type,
        schemaVersion
    );
    if (layout == nullptr)
    {
        return std::nullopt;
    }
    const auto iterator = layout->fieldSlotsByName.find(std::string(name));
    return iterator == layout->fieldSlotsByName.end()
        ? std::nullopt
        : std::optional<ComponentFieldSlotId>(iterator->second);
}

std::optional<StaticDefinitionFieldSlotId>
FrozenRuntimeCatalog::ResolveStaticDefinitionFieldSlot(
    StaticDefinitionId definition,
    std::string_view name
) const
{
    const CompiledStaticDefinition* compiled = FindStaticDefinition(
        definition
    );
    if (compiled == nullptr)
    {
        return std::nullopt;
    }
    const CompiledStaticDefinitionLayout* layout =
        FindStaticDefinitionLayout(
            compiled->type,
            compiled->schemaVersion
        );
    if (layout == nullptr)
    {
        return std::nullopt;
    }
    const auto iterator = layout->fieldSlotsByName.find(std::string(name));
    return iterator == layout->fieldSlotsByName.end()
        ? std::nullopt
        : std::optional<StaticDefinitionFieldSlotId>(iterator->second);
}

const MechanismValue* FrozenRuntimeCatalog::FindStaticDefinitionValue(
    StaticDefinitionId definition,
    StaticDefinitionFieldSlotId slot
) const
{
    const CompiledStaticDefinition* compiled = FindStaticDefinition(
        definition
    );
    return compiled != nullptr
            && slot
            && slot.value < compiled->values.size()
            && compiled->values[slot.value]
        ? &*compiled->values[slot.value]
        : nullptr;
}

std::string_view FrozenRuntimeCatalog::FieldName(
    MechanismTypeId type,
    std::uint32_t schemaVersion,
    MechanismFieldSlotId slot
) const
{
    const CompiledMechanismLayout* layout = FindLayout(
        type,
        schemaVersion
    );
    return layout != nullptr && slot.value < layout->fields.size()
        ? std::string_view(layout->fields[slot.value].name)
        : std::string_view{};
}

// One index per table (two for Static Definitions), each derived from that
// table alone. The compiler rebuilds an index right after the step that
// writes its table, so every lookup between steps sees what a full rebuild
// would have given it, without re-deriving the indexes of unchanged tables.
void FrozenRuntimeCatalog::RebuildMechanismLayoutIndex()
{
    layoutIndex_.clear();
    for (std::size_t index = 0; index < layouts_.size(); ++index)
    {
        layoutIndex_[{
            layouts_[index].type.value,
            layouts_[index].schemaVersion
        }] = index;
    }
}

void FrozenRuntimeCatalog::RebuildMechanismDefinitionIndex()
{
    definitionIndex_.clear();
    for (std::size_t index = 0; index < definitions_.size(); ++index)
    {
        definitionIndex_[definitions_[index].id.value] = index;
    }
}

void FrozenRuntimeCatalog::RebuildComponentLayoutIndex()
{
    componentLayoutIndex_.clear();
    for (std::size_t index = 0; index < componentLayouts_.size(); ++index)
    {
        componentLayoutIndex_[{
            componentLayouts_[index].type.value,
            componentLayouts_[index].schemaVersion
        }] = index;
    }
}

void FrozenRuntimeCatalog::RebuildEntityDefinitionIndex()
{
    entityDefinitionIndex_.clear();
    for (std::size_t index = 0; index < entityDefinitions_.size(); ++index)
    {
        entityDefinitionIndex_[entityDefinitions_[index].id.value] = index;
    }
}

void FrozenRuntimeCatalog::RebuildRelationLayoutIndex()
{
    relationLayoutIndex_.clear();
    for (std::size_t index = 0; index < relationLayouts_.size(); ++index)
    {
        relationLayoutIndex_[{
            relationLayouts_[index].type.value,
            relationLayouts_[index].schemaVersion
        }] = index;
    }
}

void FrozenRuntimeCatalog::RebuildRelationDefinitionIndex()
{
    relationDefinitionIndex_.clear();
    for (std::size_t index = 0;
        index < relationDefinitions_.size();
        ++index)
    {
        relationDefinitionIndex_[
            relationDefinitions_[index].id.value
        ] = index;
    }
}

void FrozenRuntimeCatalog::RebuildSpawnDefinitionIndex()
{
    spawnDefinitionIndex_.clear();
    for (std::size_t index = 0; index < spawnDefinitions_.size(); ++index)
    {
        spawnDefinitionIndex_[spawnDefinitions_[index].id.value] = index;
    }
}

void FrozenRuntimeCatalog::RebuildAlgorithmIndex()
{
    algorithmIndex_.clear();
    for (std::size_t index = 0; index < algorithms_.size(); ++index)
    {
        algorithmIndex_[{
            algorithms_[index].id.value,
            algorithms_[index].version
        }] = index;
    }
}

void FrozenRuntimeCatalog::RebuildAlgorithmProgramIndex()
{
    algorithmProgramIndex_.clear();
    for (std::size_t index = 0; index < algorithmPrograms_.size(); ++index)
    {
        algorithmProgramIndex_[
            algorithmPrograms_[index].definition.value
        ] = index;
    }
}

void FrozenRuntimeCatalog::RebuildControlledScriptProgramIndex()
{
    // emplace: the first program for a Definition wins, as it always has.
    controlledScriptProgramIndex_.clear();
    for (std::size_t index = 0;
        index < controlledScriptPrograms_.size();
        ++index)
    {
        controlledScriptProgramIndex_.emplace(
            controlledScriptPrograms_[index].definition.value,
            index
        );
    }
}

void FrozenRuntimeCatalog::RebuildCapabilityIndex()
{
    capabilityIndex_.clear();
    for (std::size_t index = 0; index < capabilities_.size(); ++index)
    {
        capabilityIndex_[{
            capabilities_[index].id.value,
            capabilities_[index].version
        }] = index;
    }
}

void FrozenRuntimeCatalog::RebuildAlgorithmCapabilityIndex()
{
    algorithmCapabilityIndex_.clear();
    for (std::size_t index = 0;
        index < algorithmCapabilityBindings_.size();
        ++index)
    {
        algorithmCapabilityIndex_[{
            algorithmCapabilityBindings_[index].algorithm.value,
            algorithmCapabilityBindings_[index].algorithmVersion
        }] = index;
    }
}

void FrozenRuntimeCatalog::RebuildStaticDefinitionLayoutIndex()
{
    staticDefinitionLayoutIndex_.clear();
    for (std::size_t index = 0;
        index < staticDefinitionLayouts_.size();
        ++index)
    {
        staticDefinitionLayoutIndex_[{
            staticDefinitionLayouts_[index].type.value,
            staticDefinitionLayouts_[index].schemaVersion
        }] = index;
    }
}

void FrozenRuntimeCatalog::RebuildStaticDefinitionIndexes()
{
    staticDefinitionIndex_.clear();
    staticDefinitionTypeIndex_.clear();
    for (std::size_t index = 0; index < staticDefinitions_.size(); ++index)
    {
        staticDefinitionIndex_[staticDefinitions_[index].id.value] = index;
        // Ascending positions in a table already sorted by id keep the
        // per-type lists in the stable order a filtered walk would produce.
        staticDefinitionTypeIndex_[staticDefinitions_[index].type.value]
            .push_back(index);
    }
}

void FrozenRuntimeCatalog::RebuildIndexes()
{
    RebuildMechanismLayoutIndex();
    RebuildMechanismDefinitionIndex();
    RebuildComponentLayoutIndex();
    RebuildEntityDefinitionIndex();
    RebuildRelationLayoutIndex();
    RebuildRelationDefinitionIndex();
    RebuildSpawnDefinitionIndex();
    RebuildAlgorithmIndex();
    RebuildAlgorithmProgramIndex();
    RebuildControlledScriptProgramIndex();
    RebuildCapabilityIndex();
    RebuildAlgorithmCapabilityIndex();
    RebuildStaticDefinitionLayoutIndex();
    RebuildStaticDefinitionIndexes();
}

}
