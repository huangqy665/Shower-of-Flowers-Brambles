#include "frozen_runtime_catalog.hpp"

#include <algorithm>
#include <limits>
#include <tuple>
#include <unordered_set>
#include <variant>

#include "fixed_point.hpp"

namespace dillen::kernel {

bool IsCandidateIndependent(const AlgorithmSemanticExpression& expression,
    AlgorithmContextSlotId slot)
{
    if (expression.root >= expression.nodes.size()) return false;
    for (const auto& node : expression.nodes)
    {
        switch (node.kind)
        {
        case AlgorithmSemanticExpressionKind::Constant:
        case AlgorithmSemanticExpressionKind::TemplateParameter:
        case AlgorithmSemanticExpressionKind::InputParameter:
        case AlgorithmSemanticExpressionKind::ScopeValue:
        case AlgorithmSemanticExpressionKind::Field:
        case AlgorithmSemanticExpressionKind::ObjectGet:
        case AlgorithmSemanticExpressionKind::ObjectContains:
            break;
        default:
            return false;
        }
        if (node.contextSlot == slot || node.aggregate || node.readPath || node.compiledReadPath)
            return false;
    }
    return true;
}

StaticFieldEquality StaticFilterEquality(const AlgorithmSemanticScope& scope,
    std::size_t index)
{
    if (scope.root != AlgorithmSemanticScopeRootKind::StaticDefinitionType
        || !scope.steps.empty() || scope.requiredEntityType || !scope.contextSlot) return {};
    const auto fieldSlot = [&](const AlgorithmSemanticExpression& expression,
        const AlgorithmSemanticExpression& other) -> StaticDefinitionFieldSlotId {
        if (expression.root >= expression.nodes.size()) return {};
        const auto& field = expression.nodes[expression.root];
        if (field.kind != AlgorithmSemanticExpressionKind::Field
            || field.fieldKind != AlgorithmSemanticFieldKind::StaticDefinition
            || field.target >= expression.nodes.size()
            || field.type.valueKind == MechanismValueKind::Null
            || field.type.valueKind == MechanismValueKind::Object
            || field.type.valueKind == MechanismValueKind::List) return {};
        const auto& target = expression.nodes[field.target];
        if (target.kind != AlgorithmSemanticExpressionKind::ScopeValue
            || target.contextSlot != scope.contextSlot
            || !IsCandidateIndependent(other, scope.contextSlot)) return {};
        return field.staticDefinitionField;
    };
    const auto equality = [&](const auto& filter) -> StaticFieldEquality {
        if (filter.compare != AlgorithmCompareOperator::Equal) return {};
        if (const auto slot = fieldSlot(filter.left, filter.right)) return {slot, true};
        return {fieldSlot(filter.right, filter.left), false};
    };
    if (index < scope.filters.size()) return equality(scope.filters[index]);
    if (index == 0 && !scope.predicates.empty()
        && scope.predicates.front().kind == AlgorithmSemanticPredicateKind::Compare)
        return equality(scope.predicates.front());
    return {};
}

namespace {

bool IndexableValue(const MechanismValue& value)
{
    if (const auto* decimal = std::get_if<double>(&value.data))
        return static_cast<bool>(DecimalToInternal(*decimal));
    return value.IsScalar() && value.Kind() != MechanismValueKind::Null;
}

bool StaticValueLess(const MechanismValue& left, const MechanismValue& right)
{
    switch (left.Kind())
    {
    case MechanismValueKind::Boolean:
        return std::get<bool>(left.data) < std::get<bool>(right.data);
    case MechanismValueKind::Integer:
        return std::get<std::int64_t>(left.data) < std::get<std::int64_t>(right.data);
    case MechanismValueKind::Decimal:
        return DecimalToInternal(std::get<double>(left.data)).scaled
            < DecimalToInternal(std::get<double>(right.data)).scaled;
    case MechanismValueKind::String:
        return std::get<std::string>(left.data) < std::get<std::string>(right.data);
    case MechanismValueKind::Reference:
    {
        const auto& first = std::get<MechanismReference>(left.data);
        const auto& second = std::get<MechanismReference>(right.data);
        return std::tie(first.kind, first.type, first.value)
            < std::tie(second.kind, second.type, second.value);
    }
    default:
        return false;
    }
}

class StaticFilterCollector
{
public:
    using Node = std::variant<const AlgorithmSemanticEffectBlock*,
        const AlgorithmSemanticPredicate*, const AlgorithmSemanticScope*,
        const AlgorithmSemanticExpression*>;

    template<class Visitor>
    void Collect(Node root, const Visitor& visit)
    {
        Add(root);
        while (!pending_.empty())
        {
            const auto node = pending_.back();
            pending_.pop_back();
            if (const auto* scope = std::get_if<const AlgorithmSemanticScope*>(&node))
                visit(**scope);
            std::visit([this](auto* current) { Expand(*current); }, node);
        }
    }

private:
    void Add(Node node)
    {
        pending_.push_back(node);
    }

    void Expand(const AlgorithmSemanticEffectBlock& block)
    {
        Add(&block.scope);
        if (block.trigger) Add(&*block.trigger);
        for (const auto& child : block.blocks) Add(&child);
        for (const auto& effect : block.effects)
        {
            if (effect.operand) Add(&*effect.operand);
            for (const auto& role : effect.invocationRoles) Add(&role.second);
            for (const auto& argument : effect.invocationArguments) Add(&argument.expression);
        }
        if (const auto& call = block.templateCall)
        {
            for (const auto& argument : call->arguments) Add(&argument);
            if (call->program && templates_.insert(call->program.get()).second)
                Add(&call->program->body);
        }
    }

    void Expand(const AlgorithmSemanticPredicate& predicate)
    {
        if (predicate.scope) Add(&*predicate.scope);
        for (const auto& child : predicate.children) Add(&child);
        Add(&predicate.left);
        Add(&predicate.right);
    }

    void Expand(const AlgorithmSemanticScope& scope)
    {
        for (const auto& filter : scope.filters)
        {
            Add(&filter.left);
            Add(&filter.right);
        }
        for (const auto& predicate : scope.predicates) Add(&predicate);
        for (const auto& neighbor : scope.graphNeighbors) Add(&neighbor);
        if (scope.graphStart) Add(&*scope.graphStart);
        if (scope.graphGoal) Add(&*scope.graphGoal);
        if (scope.graphCost) Add(&*scope.graphCost);
        if (scope.collection) Add(&*scope.collection);
    }

    void Expand(const AlgorithmSemanticExpression& expression)
    {
        for (const auto& node : expression.nodes)
            if (node.aggregate && aggregates_.insert(node.aggregate.get()).second)
            {
                Add(&node.aggregate->scope);
                Add(&node.aggregate->value);
            }
    }

    std::vector<Node> pending_;
    std::unordered_set<const AlgorithmSemanticResolvedTemplate*> templates_;
    std::unordered_set<const AlgorithmSemanticAggregate*> aggregates_;
};

}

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

std::optional<StaticFieldMatches> FrozenRuntimeCatalog::FindStaticFieldMatches(
    StaticDefinitionTypeId type,
    StaticDefinitionFieldSlotId slot,
    const MechanismValue& value,
    const StaticFieldMatches* prefix
) const
{
    const auto found = staticFieldIndexes_.find({type, prefix ? prefix->slot : slot});
    if (found == staticFieldIndexes_.end()) return std::nullopt;
    const auto& index = found->second;
    const auto* column = &index.first;
    if (prefix)
    {
        const auto next = index.next.find(slot);
        if (next == index.next.end() || prefix->positions != &index.first.positions
            || prefix->begin > prefix->end || prefix->end > prefix->positions->size())
            return std::nullopt;
        column = &next->second;
    }
    if (column->kind != value.Kind() || !IndexableValue(value)) return std::nullopt;
    const auto& definitions = StaticDefinitionIndexesOfType(type);
    const auto& positions = column->positions;
    const auto at = [&](std::uint32_t position) -> const MechanismValue& {
        const auto ordinal = prefix ? index.first.positions[position] : position;
        return *staticDefinitions_[definitions[ordinal]].values[slot.value];
    };
    auto begin = std::lower_bound(positions.begin(), positions.end(), value,
        [&](std::uint32_t position, const MechanismValue& key) {
            return StaticValueLess(at(position), key);
        });
    auto end = std::upper_bound(begin, positions.end(), value,
        [&](const MechanismValue& key, std::uint32_t position) {
            return StaticValueLess(key, at(position));
        });
    if (prefix)
    {
        begin = std::lower_bound(begin, end, prefix->begin);
        end = std::lower_bound(begin, end, prefix->end);
    }
    return StaticFieldMatches{slot, &positions,
        static_cast<std::size_t>(begin - positions.begin()),
        static_cast<std::size_t>(end - positions.begin())};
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

void FrozenRuntimeCatalog::RebuildStaticFieldIndexes()
{
    staticFieldIndexes_.clear();
    if (staticDefinitions_.empty()) return;
    const auto request = [&](const AlgorithmSemanticScope& scope) {
        const auto first = StaticFilterEquality(scope, 0);
        if (!first.slot) return;
        auto& index = staticFieldIndexes_[{scope.staticDefinitionType, first.slot}];
        const auto second = StaticFilterEquality(scope, 1);
        if (second.slot && second.slot != first.slot) index.next.try_emplace(second.slot);
    };
    {
        StaticFilterCollector collector;
        std::unordered_set<const AlgorithmSemanticProgram*> programs;
        for (const auto& program : algorithmPrograms_)
            if (program.semanticProgram && programs.insert(program.semanticProgram.get()).second)
                for (const auto& stage : program.semanticProgram->stages)
                    for (const auto& statement : stage.second)
                        collector.Collect(&statement.effectBlock, request);
        for (const auto& entry : contextPrograms_)
        {
            const auto& context = entry.second;
            collector.Collect(&context.Precondition().predicate, request);
            for (const auto& predicate : context.predicates)
                collector.Collect(&predicate.second.predicate, request);
            for (const auto& compiled : context.entries)
                collector.Collect(&compiled.transaction.effects.block, request);
        }
    }

    for (auto& entry : staticFieldIndexes_)
    {
        const auto& definitions = StaticDefinitionIndexesOfType(entry.first.first);
        if (definitions.size() < 3 || definitions.size() > std::numeric_limits<std::uint32_t>::max())
            continue;
        auto& index = entry.second;
        const auto build = [&](StaticFieldColumn& column, StaticDefinitionFieldSlotId slot,
            const std::vector<std::uint32_t>* prefix) {
            const auto count = prefix ? prefix->size() : definitions.size();
            const auto at = [&](std::uint32_t position) -> const MechanismValue* {
                const auto ordinal = prefix ? (*prefix)[position] : position;
                const auto& values = staticDefinitions_[definitions[ordinal]].values;
                return slot.value < values.size() && values[slot.value] ? &*values[slot.value] : nullptr;
            };
            for (std::size_t position = 0; position < count; ++position)
            {
                const auto rank = static_cast<std::uint32_t>(position);
                const auto* value = at(rank);
                if (!value || value->Kind() == MechanismValueKind::Null) continue;
                if (!IndexableValue(*value)
                    || (!column.positions.empty() && column.kind != value->Kind()))
                {
                    column = {};
                    return;
                }
                column.kind = value->Kind();
                column.positions.push_back(rank);
            }
            std::stable_sort(column.positions.begin(), column.positions.end(),
                [&](std::uint32_t first, std::uint32_t second) {
                    return StaticValueLess(*at(first), *at(second));
                });
        };
        build(index.first, entry.first.second, nullptr);
        for (auto& next : index.next)
            build(next.second, next.first, &index.first.positions);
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
    RebuildStaticFieldIndexes();
}

}
