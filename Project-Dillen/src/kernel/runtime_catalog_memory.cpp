#include "runtime_catalog_memory.hpp"

#include <map>
#include <memory>
#include <set>
#include <type_traits>
#include <utility>

#include "algorithm_semantic_ir.hpp"
#include "frozen_runtime_catalog.hpp"

namespace dillen::kernel {

class RuntimeCatalogMemoryInspector
{
public:
    RuntimeCatalogMemoryReport Inspect(const FrozenRuntimeCatalog& catalog)
    {
        Select("catalog_object");
        Add(sizeof(catalog), sizeof(catalog));
        current_->records = 1;
        Rows("mechanism_layouts", catalog.layouts_);
        Rows("mechanism_definitions", catalog.definitions_);
        Rows("component_layouts", catalog.componentLayouts_);
        Rows("entity_definitions", catalog.entityDefinitions_);
        Rows("relation_layouts", catalog.relationLayouts_);
        Rows("relation_definitions", catalog.relationDefinitions_);
        Rows("spawn_definitions", catalog.spawnDefinitions_);
        Rows("static_layouts", catalog.staticDefinitionLayouts_);
        Rows("static_definitions", catalog.staticDefinitions_);
        Rows("algorithm_descriptors", catalog.algorithms_);
        Rows("compiled_algorithms", catalog.algorithmPrograms_);
        Rows("compiled_scripts", catalog.controlledScriptPrograms_);
        Rows("context_programs", catalog.contextPrograms_);
        Rows("capabilities", catalog.capabilities_);
        Visit(catalog.algorithmCapabilityBindings_);
        Select("indexes");
        Visit(catalog.layoutIndex_);
        Visit(catalog.definitionIndex_);
        Visit(catalog.componentLayoutIndex_);
        Visit(catalog.entityDefinitionIndex_);
        Visit(catalog.relationLayoutIndex_);
        Visit(catalog.relationDefinitionIndex_);
        Visit(catalog.spawnDefinitionIndex_);
        Visit(catalog.algorithmIndex_);
        Visit(catalog.algorithmProgramIndex_);
        Visit(catalog.controlledScriptProgramIndex_);
        Visit(catalog.capabilityIndex_);
        Visit(catalog.algorithmCapabilityIndex_);
        Visit(catalog.staticDefinitionLayoutIndex_);
        Visit(catalog.staticDefinitionIndex_);
        Visit(catalog.staticDefinitionTypeIndex_);
        current_->records = current_->mapNodes;
        Rows("ruleset_extensions", catalog.rulesetExtensions_);
        Rows("package_lock", catalog.packageLock_.Entries());
        ++current_->uninspectedContainers;
        Rows("source_lock", catalog.sourceLock_.Entries());
        Visit(catalog.sourceLock_.SourceMapDigest());
        Rows("symbols", catalog.symbols_.Entries());
        current_->uninspectedContainers += 2;
        Rows("source_documents", catalog.sourceMap_.Documents());
        Rows("source_mappings", catalog.sourceMap_.Entries());
        RuntimeCatalogMemoryReport report;
        report.sections.reserve(sections_.size());
        for (auto& section : sections_)
        {
            report.knownPayloadBytes += section.second.knownPayloadBytes;
            report.knownCapacityBytes += section.second.knownCapacityBytes;
            report.sections.push_back(std::move(section.second));
        }
        report.entityComponents.reserve(entityComponents_.size());
        for (auto& component : entityComponents_)
            report.entityComponents.push_back(std::move(component.second));
        return report;
    }

    RuntimeCatalogMemorySection Inspect(const MechanismValue& value)
    {
        Select("value");
        current_->records = 1;
        Add(sizeof(value), sizeof(value));
        Visit(value);
        return std::move(*current_);
    }

private:
    static void Accumulate(RuntimeCatalogMemorySection& target,
        const RuntimeCatalogMemorySection& source)
    {
        constexpr std::uint64_t RuntimeCatalogMemorySection::* fields[] = {
            &RuntimeCatalogMemorySection::records,
            &RuntimeCatalogMemorySection::knownPayloadBytes,
            &RuntimeCatalogMemorySection::knownCapacityBytes,
            &RuntimeCatalogMemorySection::vectorElements,
            &RuntimeCatalogMemorySection::vectorCapacity,
            &RuntimeCatalogMemorySection::mapNodes,
            &RuntimeCatalogMemorySection::mapContainers,
            &RuntimeCatalogMemorySection::emptyMaps,
            &RuntimeCatalogMemorySection::stringCharacters,
            &RuntimeCatalogMemorySection::valueNodes,
            &RuntimeCatalogMemorySection::objectCount,
            &RuntimeCatalogMemorySection::listCount,
            &RuntimeCatalogMemorySection::expressionNodes,
            &RuntimeCatalogMemorySection::scopeNodes,
            &RuntimeCatalogMemorySection::predicateNodes,
            &RuntimeCatalogMemorySection::effectNodes,
            &RuntimeCatalogMemorySection::blockNodes,
            &RuntimeCatalogMemorySection::sharedReferences,
            &RuntimeCatalogMemorySection::uniqueSharedObjects,
            &RuntimeCatalogMemorySection::repeatedSharedReferences,
            &RuntimeCatalogMemorySection::uninspectedContainers
        };
        for (auto field : fields) target.*field += source.*field;
    }

    void Select(const char* name)
    {
        auto& section = sections_[name];
        section.name = name;
        current_ = &section;
    }

    void Add(std::uint64_t payload, std::uint64_t capacity)
    {
        current_->knownPayloadBytes += payload;
        current_->knownCapacityBytes += capacity;
    }

    template <class Container>
    void Rows(const char* name, const Container& values)
    {
        Select(name);
        current_->records += values.size();
        Visit(values);
    }

    template <class Value>
    void Visit(const Value&)
    {
        static_assert(std::is_trivially_copyable_v<Value>,
            "Catalog memory accounting needs an explicit visitor for this type");
    }

    void Visit(const std::string& value)
    {
        current_->stringCharacters += value.size();
        const auto begin = reinterpret_cast<std::uintptr_t>(&value);
        const auto storage = reinterpret_cast<std::uintptr_t>(value.data());
        if (storage < begin || storage >= begin + sizeof(value))
            Add(value.size() + 1, value.capacity() + 1);
    }

    template <class Value>
    void Visit(const std::vector<Value>& values)
    {
        current_->vectorElements += values.size();
        current_->vectorCapacity += values.capacity();
        Add(values.size() * sizeof(Value), values.capacity() * sizeof(Value));
        for (const auto& value : values) Visit(value);
    }

    // Structurally shared collections: a buffer or node reachable from more
    // than one version is counted once, and a longer version of a shared
    // list buffer adds only the elements the earlier visit did not cover.
    template <class Value>
    void Visit(const PersistentList<Value>& values)
    {
        current_->vectorElements += values.size();
        std::size_t first = 0;
        bool firstStorageVisit = true;
        const void* identity = values.StorageIdentity();
        if (identity != nullptr && values.StorageUseCount() > 1)
        {
            const auto inserted = persistentLists_.emplace(identity, 0);
            auto& covered = inserted.first->second;
            if (!inserted.second)
            {
                firstStorageVisit = false;
                if (values.size() <= covered) return;
                first = covered;
            }
            covered = values.size();
        }
        if (firstStorageVisit)
        {
            current_->vectorCapacity += values.capacity();
            Add(values.size() * sizeof(Value),
                identity == nullptr ? 0 : PersistentList<Value>::HeaderBytes() + values.capacity() * sizeof(Value));
        }
        else
            Add((values.size() - first) * sizeof(Value), 0);
        for (std::size_t index = first; index < values.size(); ++index) Visit(values[index]);
    }

    template <class Key, class Value, class Compare>
    void Visit(const PersistentMap<Key, Value, Compare>& values)
    {
        ++current_->mapContainers;
        if (values.empty()) ++current_->emptyMaps;
        values.InspectStorage([this](const auto& entry, const PersistentStorageVisit& node) {
            if (node.shared && !persistentNodes_.insert(node.identity).second) return;
            ++current_->mapNodes;
            Add(sizeof(entry), node.bytes);
            Visit(entry.first);
            Visit(entry.second);
        });
    }

    template <class Key, class Value, class Compare, class Allocator>
    void Visit(const std::map<Key, Value, Compare, Allocator>& values)
    {
        current_->mapNodes += values.size();
        ++current_->mapContainers;
        if (values.empty()) ++current_->emptyMaps;
        const auto storage = values.size() * sizeof(typename
            std::map<Key, Value, Compare, Allocator>::value_type);
        Add(storage, storage);
        for (const auto& value : values)
        {
            Visit(value.first);
            Visit(value.second);
        }
    }

    template <class First, class Second>
    void Visit(const std::pair<First, Second>& value)
    {
        Visit(value.first);
        Visit(value.second);
    }

    template <class Value>
    void Visit(const std::optional<Value>& value)
    {
        if (value) Visit(*value);
    }

    template <class Value>
    void Shared(const std::shared_ptr<Value>& value, const char* section)
    {
        if (!value) return;
        auto* previous = current_;
        Select(section);
        ++current_->sharedReferences;
        if (shared_.insert(value.get()).second)
        {
            ++current_->uniqueSharedObjects;
            ++current_->records;
            Add(sizeof(Value), sizeof(Value));
            Visit(*value);
        }
        else
        {
            ++current_->repeatedSharedReferences;
        }
        current_ = previous;
    }

    template <class Value>
    void Visit(const std::shared_ptr<Value>& value)
    {
        Shared(value, "shared_ir_auxiliary");
    }

    template <class Value>
    void Visit(const std::unique_ptr<Value>& value)
    {
        if (!value) return;
        Add(sizeof(Value), sizeof(Value));
        Visit(*value);
    }

    void Visit(const MechanismValue& value)
    {
        ++current_->valueNodes;
        if (value.Kind() == MechanismValueKind::Object) ++current_->objectCount;
        if (value.Kind() == MechanismValueKind::List) ++current_->listCount;
        std::visit([this](const auto& stored) { Visit(stored); }, value.data);
    }

    void Visit(const SharedMechanismValue& value)
    {
        const auto* owned = value.OwnedValue();
        if (owned == nullptr)
        {
            Visit(value.Read());
            return;
        }
        ++current_->sharedReferences;
        if (shared_.insert(owned).second)
        {
            ++current_->uniqueSharedObjects;
            Add(sizeof(*owned), sizeof(*owned));
            Visit(*owned);
        }
        else
            ++current_->repeatedSharedReferences;
    }

    void Visit(const SharedMechanismValues& value)
    {
        const void* identity = value.StorageIdentity();
        if (!identity) return;
        ++current_->sharedReferences;
        if (shared_.insert(identity).second)
        {
            ++current_->uniqueSharedObjects;
            Add(value.StorageBytes(), value.StorageBytes());
            Visit(value.ReadHandles());
            const auto materialized = value.MaterializedValues();
            if (materialized)
            {
                ++current_->sharedReferences;
                if (shared_.insert(materialized.get()).second)
                {
                    ++current_->uniqueSharedObjects;
                    Add(sizeof(*materialized), sizeof(*materialized));
                    Visit(*materialized);
                }
                else
                    ++current_->repeatedSharedReferences;
            }
        }
        else
            ++current_->repeatedSharedReferences;
    }

    void Visit(const MechanismFieldSchema& value)
    {
        Visit(value.name);
        Visit(value.defaultValue);
    }

    void Visit(const MechanismRoleSchema& value) { Visit(value.name); }

    void Visit(const StaticDefinitionValueSchema& value)
    {
        Visit(value.allowedValues);
        Visit(value.listElement);
        Visit(value.objectFields);
    }

    void Visit(const StaticDefinitionFieldSchema& value)
    {
        Visit(value.name);
        Visit(value.value);
        Visit(value.defaultValue);
    }

    void Visit(const CompiledMechanismLayout& value)
    {
        Visit(value.fields);
        Visit(value.roles);
        Visit(value.fieldSlotsByName);
        Visit(value.roleSlotsByName);
    }

    void Visit(const CompiledComponentLayout& value)
    {
        Visit(value.fields);
        Visit(value.fieldSlotsByName);
    }

    void Visit(const CompiledStaticDefinitionLayout& value)
    {
        Visit(value.fields);
        Visit(value.fieldSlotsByName);
    }

    void Visit(const CompiledMechanismDefinition& value)
    {
        Visit(value.initialValues);
        Visit(value.initialRoles);
        Visit(value.providedCapabilities);
    }

    void Visit(const CompiledEntityComponentDefinition& value)
    {
        auto* previous = current_;
        RuntimeCatalogMemorySection detail;
        detail.records = 1;
        current_ = &detail;
        Add(sizeof(value), sizeof(value));
        Visit(value.initialValues);
        current_ = previous;
        auto& component = entityComponents_[{value.type.value, value.schemaVersion}];
        component.component = value.type.value;
        component.schemaVersion = value.schemaVersion;
        component.initialValueSlots += value.initialValues.size();
        component.initialValueCapacity += value.initialValues.capacity();
        Accumulate(component.storage, detail);
        detail.records = 0;
        detail.knownPayloadBytes -= sizeof(value);
        detail.knownCapacityBytes -= sizeof(value);
        Accumulate(*current_, detail);
    }

    void Visit(const CompiledEntityDefinition& value) { Visit(value.components); }

    void Visit(const CompiledMechanismSpawnDefinition& value)
    {
        Visit(value.initialValues);
        Visit(value.initialRoles);
    }

    void Visit(const CompiledStaticDefinition& value) { Visit(value.values); }
    void Visit(const CapabilityRequirement& value) { Visit(value.canonicalName); }
    void Visit(const CapabilityProvision& value) { Visit(value.canonicalName); }
    void Visit(const AppliedRulesetExtension& value) { Visit(value.canonicalName); }

    void Visit(const RuntimeCapabilityContract& value)
    {
        Visit(value.canonicalName);
        Visit(value.operations);
    }

    void Visit(const CompiledAlgorithmCapabilityBinding& value)
    {
        Visit(value.capabilities);
    }

    void Visit(const AlgorithmSourceOrigin& value)
    {
        Visit(value.sourceName);
        Visit(value.virtualPath);
    }

    void Visit(const AlgorithmReadPathDefinition& value)
    {
        Visit(value.constant);
        Visit(value.selfField);
        Visit(value.role);
        Visit(value.componentField);
        Visit(value.targetField);
    }

    void Visit(const CompiledAlgorithmReadPath& value) { Visit(value.constant); }

    void Visit(const AlgorithmConditionDefinition& value)
    {
        Visit(value.field);
        Visit(value.value);
        Visit(value.left);
        Visit(value.right);
    }

    void Visit(const CompiledAlgorithmCondition& value)
    {
        Visit(value.value);
        Visit(value.left);
        Visit(value.right);
    }

    void Visit(const AlgorithmInstructionDefinition& value)
    {
        Visit(value.field);
        Visit(value.operand);
        Visit(value.conditions);
        Visit(value.componentField);
        Visit(value.payload);
        Visit(value.payloadSource);
        Visit(value.capabilityName);
        Visit(value.targetRoleName);
        Visit(value.left);
        Visit(value.right);
    }

    void Visit(const AlgorithmBytecodeInstruction& value)
    {
        Visit(value.operand);
        Visit(value.conditions);
        Visit(value.payload);
        Visit(value.payloadSource);
        Visit(value.left);
        Visit(value.right);
    }

    void Visit(const ControlledScriptStateDefinition& value)
    {
        Visit(value.name);
        Visit(value.initialValue);
    }

    void Visit(const ControlledScriptInstructionDefinition& value)
    {
        Visit(value.state);
        Visit(value.field);
        Visit(value.operand);
        Visit(value.action);
    }

    void Visit(const ControlledScriptInstruction& value)
    {
        Visit(value.operand);
        Visit(value.transact);
        Visit(value.semanticEffectBlock);
    }

    void Visit(const AlgorithmDescriptor& value)
    {
        Visit(value.canonicalName);
        Visit(value.requiredCapabilities);
        Visit(value.program.stages);
        Visit(value.script.state);
        Visit(value.script.stages);
        Visit(value.source);
        Shared(value.semanticProgram, "source_ir");
    }

    void Visit(const CompiledAlgorithmProgram& value)
    {
        Visit(value.stages);
        Shared(value.semanticProgram, "compiled_ir");
    }

    void Visit(const CompiledControlledScriptProgram& value)
    {
        Visit(value.initialState);
        Visit(value.stateSlotsByName);
        Visit(value.stages);
    }

    void Visit(const AlgorithmSemanticExpression& value) { Visit(value.nodes); }

    void Visit(const AlgorithmSemanticExpressionNode& value)
    {
        ++current_->expressionNodes;
        Visit(value.constant);
        Visit(value.readPath);
        Visit(value.aggregate);
        Visit(value.elements);
        Visit(value.objectKeys);
        Visit(value.calendarPart);
        Visit(value.contextNamespace);
        Visit(value.contextPredicate);
        Visit(value.contextName);
        Visit(value.fieldName);
        Visit(value.compiledReadPath);
    }

    void Visit(const AlgorithmSemanticScopeStep& value)
    {
        Visit(value.additionalRelations);
    }

    void Visit(const AlgorithmSemanticScopeFilter& value)
    {
        Visit(value.left);
        Visit(value.right);
    }

    void Visit(const AlgorithmSemanticContextRole& value) { Visit(value.schema); }

    void Visit(const AlgorithmSemanticScope& value)
    {
        ++current_->scopeNodes;
        Visit(value.collection);
        Visit(value.graphStart);
        Visit(value.graphGoal);
        Visit(value.graphCost);
        Visit(value.graphNeighbors);
        Visit(value.graphFrom);
        Visit(value.name);
        Visit(value.contextName);
        Visit(value.role);
        Visit(value.contextRole);
        Visit(value.steps);
        Visit(value.filters);
        Visit(value.predicates);
    }

    void Visit(const AlgorithmSemanticAggregate& value)
    {
        Visit(value.scope);
        Visit(value.value);
    }

    void Visit(const AlgorithmSemanticPredicate& value)
    {
        ++current_->predicateNodes;
        Visit(value.children);
        Visit(value.scope);
        Visit(value.left);
        Visit(value.right);
    }

    void Visit(const AlgorithmSemanticEffect::InvocationArgument& value)
    {
        Visit(value.name);
        Visit(value.expression);
    }

    void Visit(const AlgorithmSemanticEffect& value)
    {
        ++current_->effectNodes;
        Visit(value.operation);
        Visit(value.targetContext);
        Visit(value.sourceContext);
        Visit(value.fieldName);
        Visit(value.resultContext);
        Visit(value.contextNamespace);
        Visit(value.callRoles);
        Visit(value.callRoleSlots);
        Visit(value.invocationEntry);
        Visit(value.invocationRoles);
        Visit(value.invocationArguments);
        Visit(value.capabilityName);
        Visit(value.compiledOperation);
        Visit(value.operand);
    }

    void Visit(const AlgorithmSemanticEffectBlock& value)
    {
        ++current_->blockNodes;
        Visit(value.scope);
        Visit(value.trigger);
        Visit(value.effects);
        Visit(value.blocks);
        Visit(value.sequence);
        Visit(value.weights);
        Shared(value.templateCall, "template_calls");
    }

    void Visit(const AlgorithmSemanticEffectTemplate& value)
    {
        Visit(value.identity);
        Visit(value.parameterTypes);
        Visit(value.body);
    }

    void Visit(const AlgorithmSemanticResolvedTemplate& value) { Visit(value.body); }

    void Visit(const AlgorithmSemanticTemplateCall& value)
    {
        Shared(value.definition, "source_templates");
        Visit(value.targetContext);
        Visit(value.arguments);
        Shared(value.program, "resolved_templates");
        Visit(value.captures);
    }

    void Visit(const AlgorithmSemanticControl& value)
    {
        Visit(value.state);
        Visit(value.field);
        Visit(value.operand);
    }

    void Visit(const AlgorithmSemanticStatement& value)
    {
        Visit(value.effectBlock);
        Visit(value.control);
    }

    void Visit(const AlgorithmSemanticProgram& value)
    {
        Visit(value.canonicalName);
        Visit(value.source);
        Visit(value.state);
        Visit(value.stages);
    }

    void Visit(const AlgorithmSemanticQuerySubject& value) { Visit(value.roles); }

    void Visit(const AlgorithmSemanticQueryPredicate& value)
    {
        Visit(value.subject);
        Visit(value.predicate);
    }

    void Visit(const AlgorithmSemanticContextTransaction& value)
    {
        Visit(value.precondition);
        Shared(value.sharedPrecondition, "shared_preconditions");
        Visit(value.effects.subject);
        Visit(value.effects.block);
    }

    void Visit(const CompiledContextEntry& value) { Visit(value.transaction); }

    void Visit(const CompiledContextProgram& value)
    {
        Visit(value.subject);
        Visit(value.precondition);
        Shared(value.sharedPrecondition, "shared_preconditions");
        Visit(value.predicates);
        Visit(value.entries);
        Visit(value.metadata);
    }

    void Visit(const PackageLockEntry& value)
    {
        Visit(value.canonicalName);
        Visit(value.contentDigest);
        Visit(value.dependencies);
        Visit(value.providedCapabilities);
    }

    void Visit(const SourceLockEntry& value)
    {
        Visit(value.sourceLayer);
        Visit(value.virtualPath);
    }

    void Visit(const hash_register::SymbolRegistry::Entry& value)
    {
        Visit(value.domain);
        Visit(value.text);
    }

    void Visit(const source::SourceDocumentIdentity& value)
    {
        Visit(value.canonicalPath);
        Visit(value.revision);
        Visit(value.contentDigest);
    }

    void Visit(const source::SourceMapOrigin& value) { Visit(value.role); }

    void Visit(const source::SourceMapEntry& value)
    {
        Visit(value.origins);
        Visit(value.transform.canonicalName);
        Visit(value.transform.implementationDigest);
    }

    std::map<std::string, RuntimeCatalogMemorySection> sections_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, RuntimeCatalogComponentMemory> entityComponents_;
    std::set<const void*, std::less<const void*>> shared_;
    std::set<const void*, std::less<const void*>> persistentNodes_;
    std::map<const void*, std::size_t> persistentLists_;
    RuntimeCatalogMemorySection* current_ = nullptr;
};

RuntimeCatalogMemoryReport InspectRuntimeCatalogMemory(
    const FrozenRuntimeCatalog& catalog)
{
    return RuntimeCatalogMemoryInspector{}.Inspect(catalog);
}

RuntimeCatalogMemorySection InspectMechanismValueMemory(
    const MechanismValue& value)
{
    return RuntimeCatalogMemoryInspector{}.Inspect(value);
}

}
