#include "runtime_compiler.hpp"

#include "algorithm_semantic_ir.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace dillen::kernel {

namespace {

template <class Value>
class CompileSelectionWorklist
{
public:
    template <class... Arguments>
    auto emplace(Arguments&&... arguments)
    {
        const auto inserted = selected_.emplace(std::forward<Arguments>(arguments)...);
        if (inserted.second) pending_.push_back(*inserted.first);
        return inserted;
    }

    void insert(const Value& value) { emplace(value); }

    template <class Iterator>
    void insert(Iterator begin, Iterator end)
    {
        for (auto current = begin; current != end; ++current) emplace(*current);
    }

    auto begin() const { return selected_.begin(); }
    auto end() const { return selected_.end(); }
    std::size_t size() const { return selected_.size(); }

    std::vector<Value> TakePending()
    {
        std::vector<Value> pending;
        pending.swap(pending_);
        std::sort(pending.begin(), pending.end());
        return pending;
    }

private:
    std::set<Value> selected_;
    std::vector<Value> pending_;
};

struct RuntimeCompileSelection
{
    std::set<std::pair<MechanismTypeId, std::uint32_t>> schemas;
    std::set<std::pair<ComponentTypeId, std::uint32_t>> components;
    std::set<std::pair<RelationTypeId, std::uint32_t>> relations;
    CompileSelectionWorklist<MechanismDefinitionId> definitions;
    CompileSelectionWorklist<EntityDefinitionId> entityDefinitions;
    CompileSelectionWorklist<RelationDefinitionId> relationDefinitions;
    std::set<std::pair<StaticDefinitionTypeId, std::uint32_t>>
        staticDefinitionSchemas;
    CompileSelectionWorklist<StaticDefinitionId> staticDefinitions;
    CompileSelectionWorklist<MechanismSpawnDefinitionId> spawns;
    CompileSelectionWorklist<std::pair<AlgorithmId, std::uint32_t>> algorithms;
    std::set<std::pair<CapabilityId, std::uint32_t>> capabilities;
    std::set<std::string> requiredScriptEntries;
    bool usesScriptMap = false;
    std::map<std::pair<AlgorithmId, std::uint32_t>,
        std::shared_ptr<const AlgorithmSemanticProgram>> semanticPrograms;
};

using AlgorithmCompilationKey = std::tuple<
    AlgorithmId, std::uint32_t, MechanismTypeId, std::uint32_t>;

struct CachedAlgorithmCompilation
{
    std::size_t index = 0;
    bool controlledScript = false;
};

bool SameStoredDefaultValue(const MechanismValue& first, const MechanismValue& second)
{
    using Pair = std::pair<const MechanismValue*, const MechanismValue*>;
    std::vector<Pair> pending{{&first, &second}};

    while (!pending.empty())
    {
        const auto [left, right] = pending.back();
        pending.pop_back();

        if (left->Kind() != right->Kind()) return false;

        if (const auto* decimal = std::get_if<double>(&left->data))
        {
            const auto& other = std::get<double>(right->data);
            if (std::memcmp(decimal, &other, sizeof(double)) != 0) return false;
        }
        else if (const auto* list = std::get_if<MechanismValue::List>(&left->data))
        {
            const auto& other = std::get<MechanismValue::List>(right->data);
            if (list->size() != other.size()) return false;
            for (std::size_t index = list->size(); index-- > 0;)
                pending.emplace_back(&(*list)[index], &other[index]);
        }
        else if (const auto* object = std::get_if<MechanismValue::Object>(&left->data))
        {
            const auto& other = std::get<MechanismValue::Object>(right->data);
            if (object->size() != other.size()) return false;
            auto a = object->rbegin();
            auto b = other.rbegin();
            for (; a != object->rend(); ++a, ++b)
            {
                if (a->first != b->first) return false;
                pending.emplace_back(&a->second, &b->second);
            }
        }
        else if (!(*left == *right))
        {
            return false;
        }
    }
    return true;
}

// Picks the highest contract version of `capability` that falls inside `range`
// AND is declared as provided by a package in the resolved Package Lock.
// Returns nullptr otherwise. Scoping to the Package Lock (not the whole
// registry) keeps the Kernel compile self-sealing: an `invoke_capability` or
// `provides_capabilities` can only bind to a contract version the locked
// package set actually owns. Mirrors RuntimeCapabilityResolver::Resolve.
const RuntimeCapabilityContract* ResolveCapabilityVersion(
    const RuntimeCapabilityContractRegistry& contracts,
    const PackageLock& packageLock,
    CapabilityId capability,
    const CapabilityVersionRange& range
)
{
    const RuntimeCapabilityContract* best = nullptr;
    for (const PackageLockEntry& package : packageLock.Entries())
    {
        for (const CapabilityProvision& provision
            : package.providedCapabilities)
        {
            if (provision.capability != capability
                || !range.Contains(provision.version))
            {
                continue;
            }
            const RuntimeCapabilityContract* contract = contracts.Find(
                provision.capability,
                provision.version
            );
            if (contract != nullptr
                && (best == nullptr || contract->version > best->version))
            {
                best = contract;
            }
        }
    }
    return best;
}

void AddIssue(
    RuntimeCompileReport& report,
    RuntimeCompileIssueCode code,
    std::string subject,
    std::string message,
    AlgorithmSourceSpan sourceSpan = {}
)
{
    report.issues.push_back({
        code,
        std::move(subject),
        std::move(message),
        sourceSpan
    });
}

bool ExpandContextNamespaces(
    RulesetDefinition& ruleset,
    const ContextProgramRegistry* registry,
    RuntimeCompileReport& report)
{
    std::set<ContextProgramId> selected;
    for (const auto id : ruleset.requiredContextPrograms)
    {
        if (!selected.insert(id).second)
        {
            AddIssue(report, RuntimeCompileIssueCode::ContextProgramSelectionDuplicate,
                ruleset.canonicalName, "Context program identity is selected more than once: "
                    + std::to_string(id.value));
            return false;
        }
    }
    std::set<std::string> namespaces;
    for (const auto& name : ruleset.requiredContextNamespaces)
    {
        if (!IsValidMechanismSymbol(name) || name.find("::") != std::string::npos)
        {
            AddIssue(report, RuntimeCompileIssueCode::ContextProgramNamespaceInvalid,
                ruleset.canonicalName, "Context namespace must be a nonempty canonical symbol without '::': " + name);
            return false;
        }
        if (!namespaces.insert(name).second)
        {
            AddIssue(report, RuntimeCompileIssueCode::ContextProgramSelectionDuplicate,
                ruleset.canonicalName, "Context namespace is selected more than once: " + name);
            return false;
        }
        bool matched = false;
        if (registry != nullptr)
        {
            for (const auto& [id, program] : registry->All())
            {
                const auto separator = program.canonicalName.find("::");
                if (separator == std::string::npos
                    || program.canonicalName.substr(0, separator) != name) continue;
                if (separator + 2 == program.canonicalName.size()
                    || program.canonicalName.find("::", separator + 2) != std::string::npos)
                {
                    AddIssue(report, RuntimeCompileIssueCode::ContextProgramNamespaceInvalid,
                        program.canonicalName, "Selected context program must have a nonempty identity without '::'");
                    return false;
                }
                matched = true;
                selected.insert(id);
            }
        }
        if (!matched)
        {
            AddIssue(report, RuntimeCompileIssueCode::ContextProgramNamespaceMissing,
                name, "Selected context namespace has no declared programs in the frozen registry");
            return false;
        }
    }
    ruleset.requiredContextPrograms.assign(selected.begin(), selected.end());
    return true;
}

bool IsNumericKind(MechanismValueKind kind) noexcept
{
    return kind == MechanismValueKind::Integer
        || kind == MechanismValueKind::Decimal;
}

bool ComputedAssignmentAcceptsKind(
    MechanismValueKind destination,
    MechanismValueKind source,
    bool arithmetic
) noexcept
{
    if (arithmetic)
    {
        return IsNumericKind(destination)
            && (source == MechanismValueKind::Null
                || IsNumericKind(source));
    }
    return source == MechanismValueKind::Null
        || destination == source
        || (destination == MechanismValueKind::Decimal
            && source == MechanismValueKind::Integer);
}

bool ReducerAcceptsKind(
    AlgorithmReduce reduce,
    MechanismValueKind kind
) noexcept
{
    return reduce == AlgorithmReduce::RequireOne
        || reduce == AlgorithmReduce::Count
        || IsNumericKind(kind);
}

// Lowers one authored read path to slots.
//
// Every name becomes a slot here, at load time, so the run-time evaluator never
// does a string lookup. The shape rules are enforced here too rather than in
// the VM, because "this role is bound to Entities but the path reads a
// Mechanism field" is an authoring mistake that should stop the build, not
// fault an instance halfway through a campaign.
//
// The data model dictates one ordering that is worth stating plainly: a
// Mechanism Instance has fields and role slots but no Components, so a path
// that wants a Component field must go through a role slot bound to an Entity,
// and a Relation hop must start from such an Entity. There is no way to
// shortcut that, and no reason to want one.
// The part of a read path that happens once it has arrived at an Entity.
//
// Two roots arrive there: a role slot bound to Entities, and a subject handed
// in from outside. What follows -- the optional Relation hop, the Component,
// the field, and the insistence that it is numeric -- is the same both times,
// so it is written once and called twice rather than being the sort of thing
// that drifts.
// The lookups differ by WHEN the caller runs -- during compilation there are
// vectors of layouts, afterwards there is a frozen Catalog -- and nothing
// else does. Passing them in keeps that difference out of the meaning.
template <typename FindComponent, typename KnowsRelation, typename Reject>
bool LowerEntityTerminal(
    const AlgorithmReadPathDefinition& source,
    const FindComponent& findComponent,
    const KnowsRelation& knowsRelation,
    const Reject& reject,
    CompiledAlgorithmReadPath& out
)
{
    if (source.traverseRelation && !knowsRelation(source.relationType))
    {
        return reject("read path traverses an unknown Relation type");
    }

    const CompiledComponentLayout* componentLayout =
        findComponent(source.component);
    if (componentLayout == nullptr)
    {
        return reject("read path names an unknown Component type");
    }
    const auto componentField =
        componentLayout->fieldSlotsByName.find(source.componentField);
    if (componentField == componentLayout->fieldSlotsByName.end())
    {
        return reject(
            "read path names an unknown Component field: "
                + source.componentField);
    }
    const MechanismValueKind kind =
        componentLayout->fields[componentField->second.value].kind;
    if (!ReducerAcceptsKind(source.reduce, kind))
    {
        return reject(
            "read path Component field '" + source.componentField
                + "' cannot use a numeric reducer");
    }
    out.componentField = componentField->second;
    out.valueKind = source.reduce == AlgorithmReduce::Count
        ? MechanismValueKind::Integer
        : kind;
    return true;
}

bool LowerReadPath(
    const AlgorithmReadPathDefinition& source,
    const CompiledMechanismLayout& layout,
    const std::vector<CompiledMechanismLayout>& mechanismLayouts,
    const std::vector<CompiledComponentLayout>& componentLayouts,
    const std::vector<CompiledRelationLayout>& relationLayouts,
    const std::string& algorithmName,
    RuntimeCompileReport& report,
    CompiledAlgorithmReadPath& out
)
{
    const auto reject = [&](const std::string& message)
    {
        AddIssue(
            report,
            RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
            algorithmName,
            message
        );
        return false;
    };

    out = CompiledAlgorithmReadPath{};
    out.root = source.root;
    out.reduce = source.reduce;
    out.terminal = source.terminal;
    out.traverseRelation = source.traverseRelation;
    out.relationType = source.relationType;
    out.direction = source.direction;
    out.component = source.component;

    switch (source.root)
    {
    case AlgorithmReadRoot::Constant:
        out.constant = source.constant;
        if (!ReducerAcceptsKind(source.reduce, out.constant.Kind()))
        {
            return reject(
                "a read path constant cannot use a numeric reducer"
            );
        }
        out.valueKind = source.reduce == AlgorithmReduce::Count
            ? MechanismValueKind::Integer
            : out.constant.Kind();
        return true;
    case AlgorithmReadRoot::EventPayload:
        out.valueKind = source.reduce == AlgorithmReduce::Count
            ? MechanismValueKind::Integer
            : MechanismValueKind::Null;
        return true;
    case AlgorithmReadRoot::SelfField:
    {
        const auto field = layout.fieldSlotsByName.find(source.selfField);
        if (field == layout.fieldSlotsByName.end())
        {
            return reject(
                "read path names an unknown field: " + source.selfField);
        }
        const MechanismValueKind kind = layout.fields[field->second.value].kind;
        if (!ReducerAcceptsKind(source.reduce, kind))
        {
            return reject(
                "read path field '" + source.selfField
                    + "' cannot use a numeric reducer");
        }
        out.selfField = field->second;
        out.valueKind = source.reduce == AlgorithmReduce::Count
            ? MechanismValueKind::Integer
            : kind;
        return true;
    }
    case AlgorithmReadRoot::SubjectEntity:
        // Nothing hands an ALGORITHM a subject, and this overload is the
        // algorithm one. A projection lowers the same path through
        // LowerSubjectReadPath, which reaches the same terminal by the same
        // code; refusing here keeps a construct that would always fail at run
        // time from compiling and looking fine on the page.
        return reject(
            "a read path in an algorithm cannot start at a subject Entity; "
            "an algorithm is not given one"
        );
    case AlgorithmReadRoot::RoleTarget:
        break;
    }

    const auto role = layout.roleSlotsByName.find(source.role);
    if (role == layout.roleSlotsByName.end())
    {
        return reject("read path names an unknown role: " + source.role);
    }
    out.role = role->second;
    const MechanismRoleSchema& roleSchema = layout.roles[role->second.value];

    if (source.terminal == AlgorithmReadTerminal::MechanismField)
    {
        if (source.traverseRelation)
        {
            return reject(
                "a Relation hop ends at an Entity, so it cannot read a "
                "Mechanism field");
        }
        if (roleSchema.referenceKind
            != MechanismReferenceKind::MechanismInstance)
        {
            return reject(
                "role '" + source.role
                    + "' does not reference Mechanism Instances");
        }
        // Resolve against the role's DECLARED target type, not the calling
        // Mechanism's own layout. Without `reference_type` the compiler cannot
        // know which slot space `target_field` lives in; it used to fall back
        // on the caller's layout, which silently resolves to a same-named
        // field of an unrelated type and reads the wrong slot at run time.
        // That is a wrong answer rather than an error, so it is rejected now.
        if (!roleSchema.referenceType)
        {
            return reject(
                "role '" + source.role + "' must declare reference_type "
                "before a read path can name a field on its target");
        }
        const MechanismTypeId targetType{*roleSchema.referenceType};
        const CompiledMechanismLayout* targetLayout = nullptr;
        for (const CompiledMechanismLayout& candidateLayout : mechanismLayouts)
        {
            if (candidateLayout.type == targetType)
            {
                targetLayout = &candidateLayout;
                break;
            }
        }
        if (targetLayout == nullptr)
        {
            return reject(
                "role '" + source.role + "' declares a reference_type that is "
                "not a Mechanism Type in this Ruleset");
        }
        const auto field =
            targetLayout->fieldSlotsByName.find(source.targetField);
        if (field == targetLayout->fieldSlotsByName.end())
        {
            return reject(
                "read path names an unknown target field: "
                    + source.targetField);
        }
        const MechanismValueKind targetKind =
            targetLayout->fields[field->second.value].kind;
        if (!ReducerAcceptsKind(source.reduce, targetKind))
        {
            return reject(
                "read path target field '" + source.targetField
                    + "' cannot use a numeric reducer");
        }
        out.targetField = field->second;
        out.valueKind = source.reduce == AlgorithmReduce::Count
            ? MechanismValueKind::Integer
            : targetKind;
        return true;
    }

    if (source.terminal != AlgorithmReadTerminal::ComponentField)
    {
        return reject("a role read path must name a terminal field");
    }
    if (roleSchema.referenceKind != MechanismReferenceKind::Entity)
    {
        return reject(
            "role '" + source.role + "' does not reference Entities, so it "
            "cannot reach a Component");
    }
    return LowerEntityTerminal(
        source,
        [&componentLayouts](ComponentTypeId type)
            -> const CompiledComponentLayout*
        {
            for (const CompiledComponentLayout& compiled : componentLayouts)
            {
                if (compiled.type == type)
                {
                    return &compiled;
                }
            }
            return nullptr;
        },
        [&relationLayouts](RelationTypeId type)
        {
            for (const CompiledRelationLayout& relation : relationLayouts)
            {
                if (relation.type == type)
                {
                    return true;
                }
            }
            return false;
        },
        reject,
        out);
}

// A Capability Contract identity may be provided by at most ONE package in a
// composed Ruleset. Two packages both declaring `provides` for the same
// contract is a conflict, not a choice: nothing in the Kernel can say which one
// a given Definition or Algorithm meant, because MechanismDefinitionSource
// carries only a source-layer name and AlgorithmDescriptor carries no origin at
// all. Rejecting the ambiguity keeps version selection well defined without
// inventing an ownership chain. (Deliberately strict before the Demo 0.2
// contract freeze -- a later multi-provider model can relax this; it could not
// tighten it.)
bool RejectAmbiguousCapabilityProviders(
    const PackageLock& packageLock,
    RuntimeCompileReport& report
)
{
    std::map<std::uint64_t, const PackageLockEntry*> owners;
    for (const PackageLockEntry& package : packageLock.Entries())
    {
        for (const CapabilityProvision& provision
            : package.providedCapabilities)
        {
            const auto existing = owners.emplace(
                provision.capability.value,
                &package
            );
            if (!existing.second
                && existing.first->second->package != package.package)
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::IntegrityValidationFailed,
                    provision.canonicalName,
                    "Capability Contract is provided by more than one locked "
                    "Package ('" + existing.first->second->canonicalName
                        + "' and '" + package.canonicalName
                        + "'); a contract identity must have a single owner"
                );
                return false;
            }
        }
    }
    return true;
}

void CollectStaticDefinitionReferences(
    const MechanismValue& value,
    CompileSelectionWorklist<StaticDefinitionId>& output,
    std::size_t depth = 0)
{
    struct Task
    {
        const MechanismValue* value;
        std::size_t depth;
    };
    std::vector<Task> pending{{&value, depth}};
    while (!pending.empty())
    {
        const Task task = pending.back();
        pending.pop_back();
        // Preserve the original value-recursion boundary.
        if (task.depth > 64) continue;
        if (const auto* reference = std::get_if<MechanismReference>(&task.value->data))
        {
            if (reference->kind == MechanismReferenceKind::StaticDefinition)
                output.emplace(StaticDefinitionId{reference->value});
        }
        else if (const auto* list = std::get_if<MechanismValue::List>(&task.value->data))
        {
            for (auto it = list->rbegin(); it != list->rend(); ++it)
                pending.push_back({&*it, task.depth + 1});
        }
        else if (const auto* object = std::get_if<MechanismValue::Object>(&task.value->data))
        {
            for (auto it = object->rbegin(); it != object->rend(); ++it)
                pending.push_back({&it->second, task.depth + 1});
        }
    }
}

bool BuildCompileSelection(
    const RulesetDefinition& ruleset,
    const PackageLock& packageLock,
    const AlgorithmRegistry& algorithms,
    const MechanismDefinitionRegistry& definitions,
    const EntityDefinitionRegistry& entityDefinitions,
    const RelationDefinitionRegistry& relationDefinitions,
    const StaticDefinitionSchemaRegistry& staticDefinitionSchemas,
    const StaticDefinitionRegistry& staticDefinitions,
    const MechanismSpawnDefinitionRegistry& mechanismSpawns,
    const RuntimeCapabilityContractRegistry& capabilityContracts,
    RuntimeCompileSelection& output,
    RuntimeCompileReport& report,
    const ContextProgramRegistry* contextPrograms
)
{
    for (const RulesetSchemaRequirement& requirement
        : ruleset.requiredSchemas)
    {
        output.schemas.emplace(requirement.type, requirement.version);
    }
    for (const RulesetComponentRequirement& requirement
        : ruleset.requiredComponents)
    {
        output.components.emplace(requirement.type, requirement.version);
    }
    for (const RulesetRelationRequirement& requirement
        : ruleset.requiredRelations)
    {
        output.relations.emplace(requirement.type, requirement.version);
    }
    output.definitions.insert(
        ruleset.requiredDefinitions.begin(),
        ruleset.requiredDefinitions.end()
    );
    output.entityDefinitions.insert(
        ruleset.requiredEntityDefinitions.begin(),
        ruleset.requiredEntityDefinitions.end()
    );
    output.relationDefinitions.insert(
        ruleset.requiredRelationDefinitions.begin(),
        ruleset.requiredRelationDefinitions.end()
    );
    output.staticDefinitions.insert(
        ruleset.requiredStaticDefinitions.begin(),
        ruleset.requiredStaticDefinitions.end()
    );
    // The wholesale forms. Bounded by the registries, which hold exactly what
    // the locked Packages declared.
    if (ruleset.requireAllEntityDefinitions)
    {
        for (const EntityDefinition& entity : entityDefinitions.All())
        {
            output.entityDefinitions.insert(entity.id);
        }
    }
    if (ruleset.requireAllRelationDefinitions)
    {
        for (const RelationDefinition& relation : relationDefinitions.All())
        {
            output.relationDefinitions.insert(relation.id);
        }
    }
    if (ruleset.requireAllMechanismSpawns)
    {
        for (const MechanismSpawnDefinition& spawn : mechanismSpawns.All())
        {
            output.spawns.insert(spawn.id);
        }
    }
    output.spawns.insert(
        ruleset.requiredMechanismSpawns.begin(),
        ruleset.requiredMechanismSpawns.end()
    );
    for (const RulesetAlgorithmRequirement& requirement
        : ruleset.requiredAlgorithms)
    {
        output.algorithms.emplace(
            requirement.algorithm,
            requirement.version
        );
    }

    bool changed = true;
    bool contextsPending = true;
    while (changed)
    {
        changed = false;
        for (StaticDefinitionId id : output.staticDefinitions.TakePending())
        {
            const StaticDefinition* definition = staticDefinitions.Find(id);
            if (definition == nullptr)
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::IntegrityValidationFailed,
                    std::to_string(id.value),
                    "selected static Definition is missing"
                );
                return false;
            }
            changed = output.staticDefinitionSchemas.emplace(
                definition->type,
                definition->schemaVersion).second || changed;
            const std::size_t before = output.staticDefinitions.size();
            for (const auto& field : definition->fields)
            {
                CollectStaticDefinitionReferences(
                    field.second,
                    output.staticDefinitions
                );
            }
            changed = output.staticDefinitions.size() != before || changed;
        }
        for (MechanismSpawnDefinitionId id : output.spawns.TakePending())
        {
            const MechanismSpawnDefinition* spawn = mechanismSpawns.Find(id);
            if (spawn != nullptr)
            {
                changed = output.definitions.emplace(
                    spawn->definition).second || changed;
            }
        }
        for (MechanismDefinitionId id : output.definitions.TakePending())
        {
            const MechanismDefinition* definition = definitions.Find(id);
            if (definition == nullptr)
            {
                continue;
            }
            changed = output.schemas.emplace(
                definition->type,
                definition->schemaVersion).second || changed;
            if (definition->algorithm)
            {
                changed = output.algorithms.emplace(
                    definition->algorithm,
                    definition->algorithmVersion).second || changed;
            }
            for (const CapabilityProvisionDeclaration& declaration
                : definition->providedCapabilities)
            {
                const RuntimeCapabilityContract* contract =
                    ResolveCapabilityVersion(
                        capabilityContracts,
                        packageLock,
                        StableCapabilityId(declaration.capabilityName),
                        declaration.versions
                    );
                if (contract != nullptr)
                {
                    changed = output.capabilities.emplace(
                        contract->id,
                        contract->version).second || changed;
                }
            }
        }
        for (RelationDefinitionId id : output.relationDefinitions.TakePending())
        {
            const RelationDefinition* definition =
                relationDefinitions.Find(id);
            if (definition == nullptr)
            {
                continue;
            }
            changed = output.relations.emplace(
                definition->type,
                definition->schemaVersion).second || changed;
            changed = output.entityDefinitions.emplace(
                definition->source).second || changed;
            changed = output.entityDefinitions.emplace(
                definition->target).second || changed;
        }
        for (EntityDefinitionId id : output.entityDefinitions.TakePending())
        {
            const EntityDefinition* definition = entityDefinitions.Find(id);
            if (definition == nullptr)
            {
                continue;
            }
            for (const EntityComponentDefinition& component
                : definition->components)
            {
                changed = output.components.emplace(
                    component.type,
                    component.schemaVersion).second || changed;
                const auto before = output.staticDefinitions.size();
                for (const auto& field : component.fields)
                    CollectStaticDefinitionReferences(field.second, output.staticDefinitions);
                changed = output.staticDefinitions.size() != before || changed;
            }
        }
        struct DependencySource
        {
            const std::string* name = nullptr;
            const AlgorithmSemanticProgram* algorithm = nullptr;
            const ContextProgramDefinition* context = nullptr;
        };
        std::vector<DependencySource> semanticPrograms;
        for (const auto& selectedAlgorithm : output.algorithms.TakePending())
        {
            const AlgorithmDescriptor* algorithm = algorithms.Find(
                selectedAlgorithm.first,
                selectedAlgorithm.second
            );
            if (algorithm == nullptr)
            {
                continue;
            }
            if (algorithm->backend == AlgorithmBackend::Native)
            {
                continue;
            }
            auto cached = output.semanticPrograms.find(selectedAlgorithm);
            if (cached == output.semanticPrograms.end())
            {
                AlgorithmSemanticProgram semanticProgram;
                AlgorithmSemanticBuildReport semanticReport;
                ++report.statistics.semanticBuildCount;
                if (!BuildAlgorithmSemanticProgram(
                        *algorithm,
                        semanticProgram,
                        semanticReport))
                {
                    AddIssue(
                        report,
                        RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                        algorithm->canonicalName,
                        semanticReport.issues.empty()
                            ? "Algorithm Semantic IR construction failed"
                            : semanticReport.issues.front().message,
                        semanticReport.issues.empty()
                            ? AlgorithmSourceSpan{}
                            : semanticReport.issues.front().sourceSpan
                    );
                    return false;
                }
                cached = output.semanticPrograms.emplace(
                    selectedAlgorithm,
                    std::make_shared<const AlgorithmSemanticProgram>(
                        std::move(semanticProgram))).first;
            }
            semanticPrograms.push_back({
                &algorithm->canonicalName, cached->second.get(), nullptr});
            ++report.statistics.dependencyAlgorithmScans;
        }
        if (contextsPending)
        {
            for (ContextProgramId id : ruleset.requiredContextPrograms)
            {
                const auto& definition = *contextPrograms->Find(id);
                semanticPrograms.push_back({&definition.canonicalName, nullptr, &definition});
                ++report.statistics.dependencyContextScans;
            }
            contextsPending = false;
        }
        for (const auto& namedProgram : semanticPrograms)
        {
            const auto& programName = *namedProgram.name;
            const auto closeOverInstruction =
                [&](const AlgorithmInstructionDefinition& instruction) -> bool
            {
                if (instruction.kind
                    == AlgorithmInstructionKind::CreateEntity)
                {
                        if (entityDefinitions.Find(
                                instruction.entityDefinition) == nullptr)
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                programName,
                                "selected create_entity target is missing",
                                instruction.sourceSpan
                            );
                            return false;
                        }
                        changed = output.entityDefinitions.emplace(
                            instruction.entityDefinition).second || changed;
                    }
                    else if (instruction.kind
                        == AlgorithmInstructionKind::SetComponentField
                        || instruction.kind
                            == AlgorithmInstructionKind::
                                SetComponentFieldComputed)
                    {
                        bool found = false;
                        for (const EntityDefinition& entity
                            : entityDefinitions.All())
                        {
                            if (StableEntityId(entity.id)
                                == instruction.entity)
                            {
                                changed = output.entityDefinitions.emplace(
                                    entity.id).second || changed;
                                found = true;
                                break;
                            }
                        }
                        if (!found)
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                programName,
                                "selected set_component_field target is missing",
                                instruction.sourceSpan
                            );
                            return false;
                        }
                    }
                    else if (instruction.kind
                        == AlgorithmInstructionKind::SpawnMechanism)
                    {
                        if (mechanismSpawns.Find(
                                instruction.spawn) == nullptr)
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                programName,
                                "selected spawn_mechanism target is missing",
                                instruction.sourceSpan
                            );
                            return false;
                        }
                        changed = output.spawns.emplace(
                            instruction.spawn).second || changed;
                    }
                    else if (instruction.kind
                        == AlgorithmInstructionKind::InvokeCapability)
                    {
                        const RuntimeCapabilityContract* contract =
                            ResolveCapabilityVersion(
                                capabilityContracts,
                                packageLock,
                                StableCapabilityId(
                                    instruction.capabilityName
                                ),
                                instruction.capabilityVersions
                            );
                        if (contract == nullptr)
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                programName,
                                "invoke_capability names a Capability Contract "
                                "with no version compatible with the request",
                                instruction.sourceSpan
                            );
                            return false;
                        }
                        changed = output.capabilities.emplace(
                            contract->id,
                            contract->version).second || changed;
                    }
                return true;
            };
            
            enum class ScanKind : std::uint8_t
            {
                Block,
                Effect,
                FinishEffect,
                Scope,
                FinishScope,
                Predicate,
                Expression,
                ExpressionNode,
                FinishExpressionNode
            };

            struct ScanJob
            {
                ScanKind kind;
                const void* object;
            };

            std::set<const AlgorithmSemanticAggregate*>
                visitedAggregates;

            std::set<const AlgorithmSemanticEffectTemplate*>
                visitedTemplates;

            std::vector<ScanJob> pending;

            const auto push =
                [&](ScanKind kind, const auto& object)
            {
                pending.push_back({kind, &object});
            };

            // Scope 的静态定义选择必须在子节点扫描之后执行。
            const auto finishScope =
                [&](const AlgorithmSemanticScope& scope)
            {
                if (scope.root
                    == AlgorithmSemanticScopeRootKind::StaticDefinition)
                {
                    changed = output.staticDefinitions.emplace(
                        scope.staticDefinition).second || changed;
                }
                else if (scope.root
                    == AlgorithmSemanticScopeRootKind::StaticDefinitionType)
                {
                    bool hasInstances = false;

                    for (const StaticDefinition& definition
                         : staticDefinitions.All())
                    {
                        if (definition.type
                            != scope.staticDefinitionType)
                        {
                            continue;
                        }

                        hasInstances = true;

                        changed =
                            output.staticDefinitions.emplace(
                                definition.id).second || changed;
                    }

                    if (!hasInstances)
                    {
                        if (const auto* schema =
                            staticDefinitionSchemas.Latest(
                                scope.staticDefinitionType))
                        {
                            changed =
                                output.staticDefinitionSchemas.emplace(
                                    schema->type,
                                    schema->version).second || changed;
                        }
                    }
                }
            };

            const auto finishExpressionNode =
                [&](const AlgorithmSemanticExpressionNode& node)
            {
                if (node.kind == AlgorithmSemanticExpressionKind::ScriptMap) output.usesScriptMap = true;
                if (node.kind == AlgorithmSemanticExpressionKind::ScriptCall
                    || node.kind == AlgorithmSemanticExpressionKind::ScriptMap)
                    output.requiredScriptEntries.emplace(node.fieldName);
                if (node.staticDefinition)
                {
                    changed =
                        output.staticDefinitions.emplace(
                            node.staticDefinition).second || changed;
                }

                const std::size_t before =
                    output.staticDefinitions.size();

                CollectStaticDefinitionReferences(
                    node.constant,
                    output.staticDefinitions);

                changed =
                    output.staticDefinitions.size() != before
                    || changed;
            };

            // 保留 Effect 原有的依赖检查和诊断。
            const auto finishEffect =
                [&](const AlgorithmSemanticEffect& effect) -> bool
            {
                if (effect.kind
                    == AlgorithmSemanticEffectKind::CompatibilityInstruction)
                {
                    return !effect.operation
                        || closeOverInstruction(*effect.operation);
                }

                if (effect.kind
                        == AlgorithmSemanticEffectKind::CreateEntity
                    || effect.kind
                        == AlgorithmSemanticEffectKind::InstantiateEntity)
                {
                    if (entityDefinitions.Find(
                            effect.entityDefinition) == nullptr)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            programName,
                            "Semantic create Entity target is missing",
                            effect.sourceSpan);

                        return false;
                    }

                    changed =
                        output.entityDefinitions.emplace(
                            effect.entityDefinition).second || changed;
                }
                else if (effect.kind
                    == AlgorithmSemanticEffectKind::SpawnMechanism)
                {
                    if (mechanismSpawns.Find(
                            effect.spawn) == nullptr)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            programName,
                            "Semantic spawn Mechanism target is missing",
                            effect.sourceSpan);

                        return false;
                    }

                    changed = output.spawns.emplace(
                        effect.spawn).second || changed;
                }
                else if (effect.kind
                    == AlgorithmSemanticEffectKind::InvokeCapability)
                {
                    const RuntimeCapabilityContract* contract =
                        ResolveCapabilityVersion(
                            capabilityContracts,
                            packageLock,
                            StableCapabilityId(
                                effect.capabilityName),
                            effect.capabilityVersions);

                    if (contract == nullptr)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            programName,
                            "Semantic Capability Effect has no compatible contract version",
                            effect.sourceSpan);

                        return false;
                    }

                    changed = output.capabilities.emplace(
                        contract->id,
                        contract->version).second || changed;
                }

                return true;
            };

            const auto scan =
                [&](ScanKind firstKind, const auto& root) -> bool
            {
                push(firstKind, root);

                while (!pending.empty())
                {
                    const ScanJob task = pending.back();
                    pending.pop_back();

                    switch (task.kind)
                    {
                    case ScanKind::Block:
                    {
                        const auto& block =
                            *static_cast<
                                const AlgorithmSemanticEffectBlock*>(
                                    task.object);

                        for (auto it = block.blocks.rbegin();
                             it != block.blocks.rend(); ++it)
                            push(ScanKind::Block, *it);

                        for (auto it = block.effects.rbegin();
                             it != block.effects.rend(); ++it)
                            push(ScanKind::Effect, *it);

                        if (block.templateCall)
                        {
                            const auto& call =
                                *block.templateCall;

                            if (call.definition
                                && visitedTemplates.emplace(
                                    call.definition.get()).second)
                            {
                                push(
                                    ScanKind::Block,
                                    call.definition->body);
                            }

                            for (auto it = call.arguments.rbegin();
                                 it != call.arguments.rend(); ++it)
                                push(ScanKind::Expression, *it);
                        }

                        if (block.trigger)
                            push(ScanKind::Predicate, *block.trigger);

                        push(ScanKind::Scope, block.scope);
                        break;
                    }

                    case ScanKind::Effect:
                    {
                        const auto& effect =
                            *static_cast<const AlgorithmSemanticEffect*>(
                                task.object);

                        push(ScanKind::FinishEffect, effect);

                        for (auto it = effect.invocationRoles.rbegin();
                             it != effect.invocationRoles.rend(); ++it)
                            push(ScanKind::Expression, it->second);
                        for (const auto& argument : effect.invocationArguments)
                            push(ScanKind::Expression, argument.expression);

                        if (effect.operand)
                            push(ScanKind::Expression, *effect.operand);

                        break;
                    }

                    case ScanKind::FinishEffect:
                        if (!finishEffect(
                            *static_cast<const AlgorithmSemanticEffect*>(
                                task.object)))
                        {
                            return false;
                        }
                        break;

                    case ScanKind::Scope:
                    {
                        const auto& scope =
                            *static_cast<const AlgorithmSemanticScope*>(
                                task.object);

                        push(ScanKind::FinishScope, scope);

                        for (auto it = scope.predicates.rbegin();
                             it != scope.predicates.rend(); ++it)
                            push(ScanKind::Predicate, *it);

                        for (auto it = scope.graphNeighbors.rbegin();
                             it != scope.graphNeighbors.rend(); ++it)
                            push(ScanKind::Scope, *it);

                        for (auto it = scope.filters.rbegin();
                             it != scope.filters.rend(); ++it)
                        {
                            push(ScanKind::Expression, it->right);
                            push(ScanKind::Expression, it->left);
                        }

                        if (scope.graphCost)
                            push(ScanKind::Expression, *scope.graphCost);
                        if (scope.graphGoal)
                            push(ScanKind::Expression, *scope.graphGoal);
                        if (scope.graphStart)
                            push(ScanKind::Expression, *scope.graphStart);
                        if (scope.collection)
                            push(ScanKind::Expression, *scope.collection);

                        break;
                    }

                    case ScanKind::FinishScope:
                        finishScope(
                            *static_cast<const AlgorithmSemanticScope*>(
                                task.object));
                        break;

                    case ScanKind::Predicate:
                    {
                        const auto& predicate =
                            *static_cast<const AlgorithmSemanticPredicate*>(
                                task.object);

                        for (auto it = predicate.children.rbegin();
                             it != predicate.children.rend(); ++it)
                            push(ScanKind::Predicate, *it);

                        if (predicate.scope)
                            push(ScanKind::Scope, *predicate.scope);

                        push(ScanKind::Expression, predicate.right);
                        push(ScanKind::Expression, predicate.left);

                        break;
                    }

                    case ScanKind::Expression:
                    {
                        const auto& expression =
                            *static_cast<const AlgorithmSemanticExpression*>(
                                task.object);

                        for (auto it = expression.nodes.rbegin();
                             it != expression.nodes.rend(); ++it)
                            push(ScanKind::ExpressionNode, *it);

                        break;
                    }

                    case ScanKind::ExpressionNode:
                    {
                        const auto& node =
                            *static_cast<const AlgorithmSemanticExpressionNode*>(
                                task.object);

                        push(ScanKind::FinishExpressionNode, node);

                        if (node.aggregate
                            && visitedAggregates.emplace(
                                node.aggregate.get()).second)
                        {
                            push(
                                ScanKind::Expression,
                                node.aggregate->value);

                            push(
                                ScanKind::Scope,
                                node.aggregate->scope);
                        }

                        break;
                    }

                    case ScanKind::FinishExpressionNode:
                        finishExpressionNode(
                            *static_cast<
                                const AlgorithmSemanticExpressionNode*>(
                                    task.object));
                        break;
                    }
                }

                return true;
            };

            // Context Program 与普通 Algorithm 使用相同扫描器。
            if (namedProgram.context)
            {
                if (!scan(
                    ScanKind::Predicate,
                    namedProgram.context->precondition))
                {
                    return false;
                }

                for (const auto& predicate
                     : namedProgram.context->predicates)
                {
                    if (!scan(
                            ScanKind::Predicate,
                            predicate.predicate))
                    {
                        return false;
                    }
                }

                for (const auto& entry
                     : namedProgram.context->entries)
                {
                    if (!scan(ScanKind::Block, entry.effects))
                        return false;
                }
            }
            else
            {
                for (const auto& stage
                     : namedProgram.algorithm->stages)
                {
                    for (const AlgorithmSemanticStatement& statement
                         : stage.second)
                    {
                        if (statement.kind
                                == AlgorithmSemanticStatementKind::Effect
                            && !scan(
                                ScanKind::Block,
                                statement.effectBlock))
                        {
                            return false;
                        }
                    }
                }
            }
        } // for (namedProgram : semanticPrograms)
    } // while (changed)

    RuntimeCapabilityResolver capabilityResolver;
    std::vector<CapabilityRequirement> capabilityRequirements =
        ruleset.requiredCapabilities;
    for (const auto& selectedAlgorithm : output.algorithms)
    {
        const AlgorithmDescriptor* algorithm = algorithms.Find(
            selectedAlgorithm.first,
            selectedAlgorithm.second
        );
        if (algorithm != nullptr)
        {
            capabilityRequirements.insert(
                capabilityRequirements.end(),
                algorithm->requiredCapabilities.begin(),
                algorithm->requiredCapabilities.end()
            );
        }
    }
    for (const CapabilityRequirement& requirement : capabilityRequirements)
    {
        ResolvedCapabilityContract resolved;
        if (capabilityResolver.Resolve(
                requirement,
                capabilityContracts,
                packageLock,
                resolved) != CapabilityResolveResult::Resolved)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::IntegrityValidationFailed,
                requirement.canonicalName,
                "selected Runtime Capability could not be resolved"
            );
            return false;
        }
        output.capabilities.emplace(
            resolved.capability,
            resolved.version
        );
    }
    return true;
}

}

bool LowerSubjectReadPath(
    const AlgorithmReadPathDefinition& source,
    const FrozenRuntimeCatalog& catalog,
    std::uint32_t componentVersion,
    std::string& message,
    CompiledAlgorithmReadPath& out
)
{
    // The compiler, reached from the other side.
    //
    // A projection lowers a read path after the Ruleset is frozen, against a
    // Catalog rather than against the layout vectors compilation works from.
    // What the path MEANS is not restated here: the terminal is lowered by the
    // same function the algorithm path uses, with lookups that read a Catalog
    // instead of a vector.
    out = CompiledAlgorithmReadPath{};
    if (!catalog.IsFrozen())
    {
        message = "a read path can only be lowered against a frozen Catalog";
        return false;
    }
    if (source.root != AlgorithmReadRoot::SubjectEntity)
    {
        message = "a projection's read path must start at a subject Entity";
        return false;
    }
    if (source.terminal != AlgorithmReadTerminal::ComponentField)
    {
        message = "a projection's read path must end at a Component field";
        return false;
    }
    out.root = source.root;
    out.reduce = source.reduce;
    out.terminal = source.terminal;
    out.traverseRelation = source.traverseRelation;
    out.relationType = source.relationType;
    out.direction = source.direction;
    out.component = source.component;
    return LowerEntityTerminal(
        source,
        [&catalog, componentVersion](ComponentTypeId type)
        {
            return catalog.FindComponentLayout(type, componentVersion);
        },
        [&catalog](RelationTypeId type)
        {
            return catalog.FindRelationLayout(type) != nullptr;
        },
        [&message](const std::string& why)
        {
            message = why;
            return false;
        },
        out);
}

bool RuntimeCompileReport::Success() const noexcept
{
    return integrity.Success() && issues.empty();
}

bool RuntimeCompiler::Compile(
    const RulesetDefinition& ruleset,
    const PackageLock& packageLock,
    const MechanismSchemaRegistry& schemas,
    const ComponentSchemaRegistry& componentSchemas,
    const AlgorithmRegistry& algorithms,
    const MechanismDefinitionRegistry& definitions,
    const EntityDefinitionRegistry& entityDefinitions,
    const MechanismSpawnDefinitionRegistry& mechanismSpawns,
    const RuntimeCapabilityContractRegistry& capabilityContracts,
    FrozenRuntimeCatalog& output,
    RuntimeCompileReport& report
) const
{
    RelationSchemaRegistry relationSchemas;
    relationSchemas.Freeze();
    RelationDefinitionRegistry relationDefinitions;
    relationDefinitions.Freeze();
    return Compile(
        ruleset,
        packageLock,
        schemas,
        componentSchemas,
        relationSchemas,
        algorithms,
        definitions,
        entityDefinitions,
        relationDefinitions,
        mechanismSpawns,
        capabilityContracts,
        output,
        report
    );
}

bool RuntimeCompiler::Compile(
    const RulesetDefinition& ruleset,
    const PackageLock& packageLock,
    const MechanismSchemaRegistry& schemas,
    const ComponentSchemaRegistry& componentSchemas,
    const RelationSchemaRegistry& relationSchemas,
    const AlgorithmRegistry& algorithms,
    const MechanismDefinitionRegistry& definitions,
    const EntityDefinitionRegistry& entityDefinitions,
    const RelationDefinitionRegistry& relationDefinitions,
    const MechanismSpawnDefinitionRegistry& mechanismSpawns,
    const RuntimeCapabilityContractRegistry& capabilityContracts,
    FrozenRuntimeCatalog& output,
    RuntimeCompileReport& report
) const
{
    SourceLock sourceLock;
    std::string message;
    SourceLockBuilder{}.Build({}, sourceLock, message);
    return Compile(
        ruleset,
        packageLock,
        sourceLock,
        schemas,
        componentSchemas,
        relationSchemas,
        algorithms,
        definitions,
        entityDefinitions,
        relationDefinitions,
        mechanismSpawns,
        capabilityContracts,
        output,
        report
    );
}

bool RuntimeCompiler::Compile(
    const RulesetDefinition& ruleset,
    const PackageLock& packageLock,
    const SourceLock& sourceLock,
    const MechanismSchemaRegistry& schemas,
    const ComponentSchemaRegistry& componentSchemas,
    const RelationSchemaRegistry& relationSchemas,
    const AlgorithmRegistry& algorithms,
    const MechanismDefinitionRegistry& definitions,
    const EntityDefinitionRegistry& entityDefinitions,
    const RelationDefinitionRegistry& relationDefinitions,
    const MechanismSpawnDefinitionRegistry& mechanismSpawns,
    const RuntimeCapabilityContractRegistry& capabilityContracts,
    FrozenRuntimeCatalog& output,
    RuntimeCompileReport& report
) const
{
    StaticDefinitionSchemaRegistry staticDefinitionSchemas;
    staticDefinitionSchemas.Freeze();
    StaticDefinitionRegistry staticDefinitions;
    StaticDefinitionFreezeReport staticFreezeReport;
    staticDefinitions.Freeze(staticFreezeReport);
    return Compile(
        ruleset,
        packageLock,
        sourceLock,
        schemas,
        componentSchemas,
        relationSchemas,
        staticDefinitionSchemas,
        algorithms,
        definitions,
        entityDefinitions,
        relationDefinitions,
        staticDefinitions,
        mechanismSpawns,
        capabilityContracts,
        output,
        report
    );
}

bool RuntimeCompiler::Compile(
    const RulesetDefinition& requestedRuleset,
    const PackageLock& packageLock,
    const SourceLock& sourceLock,
    const MechanismSchemaRegistry& schemas,
    const ComponentSchemaRegistry& componentSchemas,
    const RelationSchemaRegistry& relationSchemas,
    const StaticDefinitionSchemaRegistry& staticDefinitionSchemas,
    const AlgorithmRegistry& algorithms,
    const MechanismDefinitionRegistry& definitions,
    const EntityDefinitionRegistry& entityDefinitions,
    const RelationDefinitionRegistry& relationDefinitions,
    const StaticDefinitionRegistry& staticDefinitions,
    const MechanismSpawnDefinitionRegistry& mechanismSpawns,
    const RuntimeCapabilityContractRegistry& capabilityContracts,
    FrozenRuntimeCatalog& output,
    RuntimeCompileReport& report,
    const source::SourceMap* sourceMap,
    const ContextProgramRegistry* contextPrograms
) const
{
    output = {};
    report = {};
    RulesetDefinition ruleset = requestedRuleset;
    if (((!ruleset.requiredContextPrograms.empty() || !ruleset.requiredContextNamespaces.empty())
            && contextPrograms == nullptr)
        || (contextPrograms && !contextPrograms->IsFrozen()))
    {
        AddIssue(report, RuntimeCompileIssueCode::IntegrityValidationFailed,
            ruleset.canonicalName, "selected context programs require a frozen registry");
        return false;
    }
    if (!ExpandContextNamespaces(ruleset, contextPrograms, report)) return false;
    for (ContextProgramId id : ruleset.requiredContextPrograms)
    {
        if (!contextPrograms->Find(id))
        {
            AddIssue(report, RuntimeCompileIssueCode::AlgorithmProgramMissing,
                std::to_string(id.value), "selected context program is not declared");
            return false;
        }
    }
    if (!sourceLock.IsResolved())
    {
        AddIssue(
            report,
            RuntimeCompileIssueCode::IntegrityValidationFailed,
            ruleset.canonicalName,
            "Source Lock must be resolved before Runtime compilation"
        );
        return false;
    }
    if (sourceMap != nullptr)
    {
        std::string sourceMapMessage;
        if (!sourceMap->Validate(sourceMapMessage))
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::IntegrityValidationFailed,
                ruleset.canonicalName,
                sourceMapMessage.empty()
                    ? "Source Map is invalid"
                    : std::move(sourceMapMessage)
            );
            return false;
        }
        std::string sourceMapDigest;
        if (!source::ComputeSourceMapDigest(
                *sourceMap,
                sourceMapDigest,
                sourceMapMessage)
            || sourceMapDigest != sourceLock.SourceMapDigest())
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::IntegrityValidationFailed,
                ruleset.canonicalName,
                "Source Map does not match the resolved Source Lock"
            );
            return false;
        }
    }
    else if (!sourceLock.SourceMapDigest().empty())
    {
        AddIssue(
            report,
            RuntimeCompileIssueCode::IntegrityValidationFailed,
            ruleset.canonicalName,
            "Source Lock carries provenance but no Source Map was supplied"
        );
        return false;
    }
    RulesetIntegrityValidator validator;
    if (!validator.Validate(
            ruleset,
            packageLock,
            schemas,
            componentSchemas,
            relationSchemas,
            algorithms,
            definitions,
            entityDefinitions,
            relationDefinitions,
            mechanismSpawns,
            capabilityContracts,
            report.integrity))
    {
        AddIssue(
            report,
            RuntimeCompileIssueCode::IntegrityValidationFailed,
            ruleset.canonicalName,
            "Ruleset integrity validation failed"
        );
        return false;
    }
    if (!staticDefinitionSchemas.IsFrozen()
        || !staticDefinitions.IsFrozen())
    {
        AddIssue(
            report,
            RuntimeCompileIssueCode::IntegrityValidationFailed,
            ruleset.canonicalName,
            "static Definition registries must be frozen before Runtime "
            "compilation"
        );
        return false;
    }
    for (StaticDefinitionId requirement
        : ruleset.requiredStaticDefinitions)
    {
        if (staticDefinitions.Find(requirement) == nullptr)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::IntegrityValidationFailed,
                std::to_string(requirement.value),
                "required static Definition is missing"
            );
            return false;
        }
    }

    if (!RejectAmbiguousCapabilityProviders(packageLock, report))
    {
        return false;
    }

    RuntimeCompileSelection selection;
    if (!BuildCompileSelection(
            ruleset,
            packageLock,
            algorithms,
            definitions,
            entityDefinitions,
            relationDefinitions,
            staticDefinitionSchemas,
            staticDefinitions,
            mechanismSpawns,
            capabilityContracts,
            selection,
            report,
            contextPrograms))
    {
        return false;
    }

    FrozenRuntimeCatalog candidate;
    auto semanticResolutionCache = CreateAlgorithmSemanticResolutionCache();

    // Every canonical name this Ruleset declares, recorded against the id it
    // minted -- in one table, before anything else is compiled.
    //
    // Two things come out of this. The catalog gains the ability to SAY what
    // an id is, which it could not do at all: nothing downstream of here
    // carries a canonical name, so a runtime fault could name a slot and
    // never a symbol. And a collision between two different names becomes a
    // compile failure across every domain at once, which the twelve
    // per-registry scans could not manage -- each compared a registry only
    // against itself.
    {
        bool collided = false;
        const auto intern = [&](
            std::string_view domain,
            const std::string& name,
            std::uint64_t id)
        {
            if (collided) return;
            if (candidate.symbols_.Intern(domain, name, id)
                != hash_register::SymbolRegistry::InternResult::Collision)
            {
                return;
            }
            collided = true;
            const std::uint64_t existingByName =
                candidate.symbols_.Find(domain, name);
            const std::string existing = existingByName != 0
                ? candidate.symbols_.Describe(existingByName)
                : candidate.symbols_.Describe(id);
            AddIssue(
                report,
                RuntimeCompileIssueCode::SymbolCollision,
                name,
                "collides with '" + existing
                    + "', so the Ruleset declares two things the engine "
                      "cannot tell apart"
            );
        };
        intern("ruleset:", ruleset.canonicalName, ruleset.id.value);
        for (const PackageLockEntry& package : packageLock.Entries())
        {
            intern("package:", package.canonicalName, package.package.value);
        }
        for (const auto& selected : selection.schemas)
        {
            const MechanismSchema* value = schemas.Find(
                selected.first, selected.second);
            if (value != nullptr)
                intern("mechanism_type:", value->canonicalName,
                    value->type.value);
        }
        for (const auto& selected : selection.components)
        {
            const ComponentSchema* value = componentSchemas.Find(
                selected.first, selected.second);
            if (value != nullptr)
                intern("component_type:", value->canonicalName,
                    value->type.value);
        }
        for (const auto& selected : selection.relations)
        {
            const RelationSchema* value = relationSchemas.Find(
                selected.first, selected.second);
            if (value != nullptr)
                intern("relation_type:", value->canonicalName,
                    value->type.value);
        }
        for (const auto& selected : selection.staticDefinitionSchemas)
        {
            const StaticDefinitionSchema* value =
                staticDefinitionSchemas.Find(selected.first, selected.second);
            if (value != nullptr)
                intern("static_definition_type:", value->canonicalName,
                    value->type.value);
        }
        for (const auto& selected : selection.algorithms)
        {
            const AlgorithmDescriptor* value = algorithms.Find(
                selected.first, selected.second);
            if (value != nullptr)
                intern("algorithm:", value->canonicalName, value->id.value);
        }
        for (MechanismDefinitionId selected : selection.definitions)
        {
            const MechanismDefinition* value = definitions.Find(selected);
            if (value != nullptr)
                intern("mechanism_definition:", value->canonicalName,
                    value->id.value);
        }
        for (EntityDefinitionId selected : selection.entityDefinitions)
        {
            const EntityDefinition* value = entityDefinitions.Find(selected);
            if (value != nullptr)
                intern("entity_definition:", value->canonicalName,
                    value->id.value);
        }
        for (RelationDefinitionId selected : selection.relationDefinitions)
        {
            const RelationDefinition* value = relationDefinitions.Find(selected);
            if (value != nullptr)
                intern("relation_definition:", value->canonicalName,
                    value->id.value);
        }
        for (StaticDefinitionId selected : selection.staticDefinitions)
        {
            const StaticDefinition* value = staticDefinitions.Find(selected);
            if (value != nullptr)
                intern("static_definition:", value->canonicalName,
                    value->id.value);
        }
        for (MechanismSpawnDefinitionId selected : selection.spawns)
        {
            const MechanismSpawnDefinition* value = mechanismSpawns.Find(
                selected);
            if (value != nullptr)
            {
                const MechanismDefinition* owner = definitions.Find(
                    value->definition);
                const std::string qualifiedName = owner == nullptr
                    ? std::to_string(value->definition.value) + "/"
                        + value->canonicalName
                    : owner->canonicalName + "/" + value->canonicalName;
                intern("mechanism_spawn:", qualifiedName, value->id.value);
            }
        }
        for (const auto& selected : selection.capabilities)
        {
            const RuntimeCapabilityContract* value = capabilityContracts.Find(
                selected.first, selected.second);
            if (value != nullptr)
                intern("capability:", value->canonicalName, value->id.value);
        }
        for (ContextProgramId id : ruleset.requiredContextPrograms)
        {
            const auto& program = *contextPrograms->Find(id);
            intern(SymbolDomain(id), program.canonicalName, id.value);
            for (const auto& predicate : program.predicates)
                intern(SymbolDomain(predicate.id), program.canonicalName + "::" + predicate.name,
                    predicate.id.value);
            for (const auto& entry : program.entries)
                if (entry.id) intern(SymbolDomain(entry.id),
                    program.canonicalName + "::" + entry.name, entry.id.value);
        }
        if (collided) return false;
        // Frozen with the catalog. Nothing interns after compilation -- see
        // SymbolRegistry for why this is not a mutable global table.
        candidate.symbols_.Freeze();
    }

    candidate.ruleset_ = ruleset.id;
    candidate.rulesetVersion_ = ruleset.version;
    candidate.rulesetExtensions_ = ruleset.appliedExtensions;
    candidate.packageLock_ = packageLock;
    candidate.sourceLock_ = sourceLock;
    if (sourceMap != nullptr)
    {
        candidate.sourceMap_ = *sourceMap;
    }
    candidate.fingerprint_ = ComputeRulesetFingerprint(
        ruleset,
        packageLock,
        sourceLock
    );

    candidate.staticDefinitionLayouts_.reserve(
        selection.staticDefinitionSchemas.size()
    );
    for (const auto& selectedSchema : selection.staticDefinitionSchemas)
    {
        const StaticDefinitionSchema* schema = staticDefinitionSchemas.Find(
            selectedSchema.first,
            selectedSchema.second
        );
        if (schema == nullptr)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::DefinitionLayoutMissing,
                std::to_string(selectedSchema.first.value),
                "static Definition has no selected Schema"
            );
            return false;
        }
        if (schema->fields.size()
            > std::numeric_limits<std::uint32_t>::max())
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::SlotCapacityExceeded,
                schema->canonicalName,
                "static Definition Schema exceeds 32-bit Runtime Slot "
                "capacity"
            );
            return false;
        }
        CompiledStaticDefinitionLayout layout;
        layout.type = schema->type;
        layout.schemaVersion = schema->version;
        layout.fields = schema->fields;
        std::sort(
            layout.fields.begin(),
            layout.fields.end(),
            [](const StaticDefinitionFieldSchema& first,
               const StaticDefinitionFieldSchema& second)
            {
                return first.name < second.name;
            }
        );
        for (std::size_t index = 0; index < layout.fields.size(); ++index)
        {
            layout.fieldSlotsByName.emplace(
                layout.fields[index].name,
                StaticDefinitionFieldSlotId{
                    static_cast<std::uint32_t>(index)
                }
            );
        }
        candidate.staticDefinitionLayouts_.push_back(std::move(layout));
    }
    std::sort(
        candidate.staticDefinitionLayouts_.begin(),
        candidate.staticDefinitionLayouts_.end(),
        [](const CompiledStaticDefinitionLayout& first,
           const CompiledStaticDefinitionLayout& second)
        {
            return first.type != second.type
                ? first.type < second.type
                : first.schemaVersion < second.schemaVersion;
        }
    );
    candidate.RebuildStaticDefinitionLayoutIndex();

    candidate.staticDefinitions_.reserve(selection.staticDefinitions.size());
    for (StaticDefinitionId selectedDefinition
        : selection.staticDefinitions)
    {
        const StaticDefinition& definition = *staticDefinitions.Find(
            selectedDefinition
        );
        const CompiledStaticDefinitionLayout* layout =
            candidate.FindStaticDefinitionLayout(
                definition.type,
                definition.schemaVersion
            );
        if (layout == nullptr)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::DefinitionLayoutMissing,
                definition.canonicalName,
                "static Definition has no compiled Runtime Layout"
            );
            return false;
        }
        CompiledStaticDefinition compiled;
        compiled.id = definition.id;
        compiled.type = definition.type;
        compiled.schemaVersion = definition.schemaVersion;
        compiled.values.resize(layout->fields.size());
        for (const auto& field : definition.fields)
        {
            const auto slot = layout->fieldSlotsByName.find(field.first);
            if (slot == layout->fieldSlotsByName.end())
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::DefinitionFieldMissing,
                    definition.canonicalName,
                    "static Definition field has no compiled Slot"
                );
                return false;
            }
            compiled.values[slot->second.value] = field.second;
        }
        candidate.staticDefinitions_.push_back(std::move(compiled));
    }
    std::sort(
        candidate.staticDefinitions_.begin(),
        candidate.staticDefinitions_.end(),
        [](const CompiledStaticDefinition& first,
           const CompiledStaticDefinition& second)
        {
            return first.id < second.id;
        }
    );
    candidate.RebuildStaticDefinitionIndexes();

    candidate.layouts_.reserve(selection.schemas.size());
    for (const auto& selectedSchema : selection.schemas)
    {
        const MechanismSchema& schema = *schemas.Find(
            selectedSchema.first,
            selectedSchema.second
        );
        if (schema.fields.size()
                > std::numeric_limits<std::uint32_t>::max()
            || schema.roles.size()
                > std::numeric_limits<std::uint32_t>::max())
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::SlotCapacityExceeded,
                schema.canonicalName,
                "Schema exceeds 32-bit Runtime Slot capacity"
            );
            return false;
        }

        CompiledMechanismLayout layout;
        layout.type = schema.type;
        layout.schemaVersion = schema.version;
        layout.fields = schema.fields;
        layout.roles = schema.roles;
        std::sort(
            layout.fields.begin(),
            layout.fields.end(),
            [](const MechanismFieldSchema& first,
               const MechanismFieldSchema& second)
            {
                return first.name < second.name;
            }
        );
        std::sort(
            layout.roles.begin(),
            layout.roles.end(),
            [](const MechanismRoleSchema& first,
               const MechanismRoleSchema& second)
            {
                return first.name < second.name;
            }
        );
        for (std::size_t index = 0; index < layout.fields.size(); ++index)
        {
            layout.fieldSlotsByName.emplace(
                layout.fields[index].name,
                MechanismFieldSlotId{static_cast<std::uint32_t>(index)}
            );
        }
        for (std::size_t index = 0; index < layout.roles.size(); ++index)
        {
            layout.roleSlotsByName.emplace(
                layout.roles[index].name,
                MechanismRoleSlotId{static_cast<std::uint32_t>(index)}
            );
        }
        candidate.layouts_.push_back(std::move(layout));
    }
    std::sort(
        candidate.layouts_.begin(),
        candidate.layouts_.end(),
        [](const CompiledMechanismLayout& first,
           const CompiledMechanismLayout& second)
        {
            if (first.type != second.type)
            {
                return first.type < second.type;
            }
            return first.schemaVersion < second.schemaVersion;
        }
    );
    candidate.RebuildMechanismLayoutIndex();

    candidate.relationLayouts_.reserve(selection.relations.size());
    for (const auto& selectedRelation : selection.relations)
    {
        const RelationSchema& schema = *relationSchemas.Find(
            selectedRelation.first,
            selectedRelation.second
        );
        candidate.relationLayouts_.push_back({
            schema.type,
            schema.version,
            schema.sourceType,
            schema.targetType,
            schema.allowSelf
        });
    }
    std::sort(
        candidate.relationLayouts_.begin(),
        candidate.relationLayouts_.end(),
        [](const CompiledRelationLayout& first,
           const CompiledRelationLayout& second)
        {
            return first.type != second.type
                ? first.type < second.type
                : first.schemaVersion < second.schemaVersion;
        }
    );
    candidate.RebuildRelationLayoutIndex();

    candidate.componentLayouts_.reserve(selection.components.size());
    for (const auto& selectedComponent : selection.components)
    {
        const ComponentSchema& schema = *componentSchemas.Find(
            selectedComponent.first,
            selectedComponent.second
        );
        if (schema.fields.size()
            > std::numeric_limits<std::uint32_t>::max())
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::SlotCapacityExceeded,
                schema.canonicalName,
                "Component Schema exceeds 32-bit Runtime Slot capacity"
            );
            return false;
        }
        CompiledComponentLayout layout;
        layout.type = schema.type;
        layout.schemaVersion = schema.version;
        layout.fields = schema.fields;
        std::sort(
            layout.fields.begin(),
            layout.fields.end(),
            [](const MechanismFieldSchema& first,
               const MechanismFieldSchema& second)
            {
                return first.name < second.name;
            }
        );
        for (std::size_t index = 0; index < layout.fields.size(); ++index)
        {
            layout.fieldSlotsByName.emplace(
                layout.fields[index].name,
                ComponentFieldSlotId{static_cast<std::uint32_t>(index)}
            );
        }
        candidate.componentLayouts_.push_back(std::move(layout));
    }
    std::sort(
        candidate.componentLayouts_.begin(),
        candidate.componentLayouts_.end(),
        [](const CompiledComponentLayout& first,
           const CompiledComponentLayout& second)
        {
            if (first.type != second.type)
            {
                return first.type < second.type;
            }
            return first.schemaVersion < second.schemaVersion;
        }
    );
    // A Component Type may appear at exactly ONE Schema version in a composed
    // Ruleset.
    //
    // Field Slots are assigned per (type, version) by sorted field name, so
    // two versions of one type give slot 3 two different meanings. Every
    // instruction that reaches a Component through a role carries the type and
    // the slot but no version -- it cannot carry one, because the Entity it
    // will write is not known until run time, and different Entities may
    // declare different versions of the same Component. Under two versions
    // such an instruction is not merely unchecked, it is unanswerable.
    //
    // This is the same ruling RejectAmbiguousCapabilityProviders makes for
    // contract providers, for the same reason: the ambiguity is rejected
    // rather than resolved by a rule nobody can see. Deliberately strict --
    // a later per-Entity version model can relax this; it could not tighten
    // it once content depends on the looseness.
    for (std::size_t index = 1;
        index < candidate.componentLayouts_.size();
        ++index)
    {
        const CompiledComponentLayout& previous =
            candidate.componentLayouts_[index - 1];
        const CompiledComponentLayout& current =
            candidate.componentLayouts_[index];
        if (previous.type == current.type)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::ComponentSchemaVersionAmbiguous,
                componentSchemas.Find(current.type, current.schemaVersion)
                    ->canonicalName,
                "Component Type is selected at two Schema versions ("
                    + std::to_string(previous.schemaVersion) + " and "
                    + std::to_string(current.schemaVersion)
                    + "); a composed Ruleset may select only one"
            );
            return false;
        }
    }
    candidate.RebuildComponentLayoutIndex();

    candidate.definitions_.reserve(selection.definitions.size());
    for (MechanismDefinitionId selectedDefinition : selection.definitions)
    {
        const MechanismDefinition& definition =
            *definitions.Find(selectedDefinition);
        const CompiledMechanismLayout* layout = candidate.FindLayout(
            definition.type,
            definition.schemaVersion
        );
        if (layout == nullptr)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::DefinitionLayoutMissing,
                definition.canonicalName,
                "Definition has no compiled Runtime Layout"
            );
            return false;
        }

        CompiledMechanismDefinition compiled;
        compiled.id = definition.id;
        compiled.type = definition.type;
        compiled.schemaVersion = definition.schemaVersion;
        compiled.algorithm = definition.algorithm;
        compiled.algorithmVersion = definition.algorithmVersion;
        compiled.initialValues.resize(layout->fields.size());
        compiled.initialRoles.resize(layout->roles.size());
        for (const CapabilityProvisionDeclaration& declaration
            : definition.providedCapabilities)
        {
            const RuntimeCapabilityContract* contract =
                ResolveCapabilityVersion(
                    capabilityContracts,
                    packageLock,
                    StableCapabilityId(declaration.capabilityName),
                    declaration.versions
                );
            if (contract == nullptr)
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::IntegrityValidationFailed,
                    definition.canonicalName,
                    "provides_capabilities names a Capability Contract with "
                    "no version inside the declared range"
                );
                return false;
            }
            compiled.providedCapabilities.push_back({
                contract->id,
                contract->canonicalName,
                contract->version
            });
        }
        std::sort(
            compiled.providedCapabilities.begin(),
            compiled.providedCapabilities.end(),
            [](const CapabilityProvision& first,
               const CapabilityProvision& second)
            {
                if (first.capability != second.capability)
                {
                    return first.capability < second.capability;
                }
                return first.version < second.version;
            }
        );
        for (const auto& field : definition.fields)
        {
            const auto slot = layout->fieldSlotsByName.find(field.first);
            if (slot == layout->fieldSlotsByName.end())
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::DefinitionFieldMissing,
                    definition.canonicalName,
                    "Definition field has no compiled Slot"
                );
                return false;
            }
            compiled.initialValues[slot->second.value] = field.second;
        }
        for (const auto& role : definition.roles)
        {
            const auto slot = layout->roleSlotsByName.find(role.first);
            if (slot == layout->roleSlotsByName.end())
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::DefinitionRoleMissing,
                    definition.canonicalName,
                    "Definition role has no compiled Slot"
                );
                return false;
            }
            compiled.initialRoles[slot->second.value] = role.second;
        }
        candidate.definitions_.push_back(std::move(compiled));
    }
    std::sort(
        candidate.definitions_.begin(),
        candidate.definitions_.end(),
        [](const CompiledMechanismDefinition& first,
           const CompiledMechanismDefinition& second)
        {
            return first.id < second.id;
        }
    );

    struct ComponentDefaults
    {
        SharedMechanismValues values;
        std::size_t nonNullValues = 0;
    };
    std::map<std::pair<ComponentTypeId, std::uint32_t>, ComponentDefaults> componentDefaults;
    candidate.entityDefinitions_.reserve(selection.entityDefinitions.size());
    for (EntityDefinitionId selectedDefinition
        : selection.entityDefinitions)
    {
        const EntityDefinition& definition =
            *entityDefinitions.Find(selectedDefinition);
        CompiledEntityDefinition compiled;
        compiled.id = definition.id;
        compiled.type = definition.type;
        compiled.components.reserve(definition.components.size());
        compiled.instantiateInitially = definition.instantiateInitially;
        for (const EntityComponentDefinition& component
            : definition.components)
        {
            const CompiledComponentLayout* layout =
                candidate.FindComponentLayout(
                    component.type,
                    component.schemaVersion
                );
            if (layout == nullptr)
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::EntityComponentLayoutMissing,
                    definition.canonicalName,
                    "Entity component has no compiled Runtime Layout"
                );
                return false;
            }
            CompiledEntityComponentDefinition compiledComponent;
            compiledComponent.type = component.type;
            compiledComponent.schemaVersion = component.schemaVersion;
            auto defaults = componentDefaults.find({component.type, component.schemaVersion});
            if (defaults == componentDefaults.end())
            {
                std::vector<MechanismValue> values;
                values.reserve(layout->fields.size());
                std::size_t nonNullValues = 0;
                for (const auto& field : layout->fields)
                {
                    values.push_back(field.defaultValue ? *field.defaultValue : MechanismValue{});
                    if (values.back().Kind() != MechanismValueKind::Null) ++nonNullValues;
                }
                defaults = componentDefaults.emplace(
                    std::make_pair(component.type, component.schemaVersion),
                    ComponentDefaults{SharedMechanismValues(std::move(values)), nonNullValues}).first;
            }
            bool defaultsOnly = true;
            std::size_t presentDefaults = 0;
            for (const auto& field : component.fields)
            {
                const auto slot = layout->fieldSlotsByName.find(field.first);
                if (slot == layout->fieldSlotsByName.end())
                {
                    AddIssue(
                        report,
                        RuntimeCompileIssueCode::EntityComponentFieldMissing,
                        definition.canonicalName,
                        "Entity component field has no compiled Slot"
                    );
                    return false;
                }
                const auto& defaultValue = defaults->second.values[slot->second.value];
                if (defaultValue.Kind() != MechanismValueKind::Null) ++presentDefaults;
                if (!SameStoredDefaultValue(field.second, defaultValue)) defaultsOnly = false;
            }
            if (defaultsOnly && presentDefaults == defaults->second.nonNullValues)
                compiledComponent.initialValues = defaults->second.values;
            else
            {
                std::vector<MechanismValue> values(layout->fields.size());
                for (const auto& field : component.fields)
                    values[layout->fieldSlotsByName.at(field.first).value] = field.second;
                compiledComponent.initialValues = SharedMechanismValues(std::move(values));
            }
            compiled.components.push_back(std::move(compiledComponent));
        }
        candidate.entityDefinitions_.push_back(std::move(compiled));
    }
    std::sort(
        candidate.entityDefinitions_.begin(),
        candidate.entityDefinitions_.end(),
        [](const CompiledEntityDefinition& first,
           const CompiledEntityDefinition& second)
        {
            return first.id < second.id;
        }
    );
    candidate.RebuildMechanismDefinitionIndex();
    candidate.RebuildEntityDefinitionIndex();

    candidate.relationDefinitions_.reserve(
        selection.relationDefinitions.size()
    );
    for (RelationDefinitionId selectedDefinition
        : selection.relationDefinitions)
    {
        const RelationDefinition& definition =
            *relationDefinitions.Find(selectedDefinition);
        if (candidate.FindRelationLayout(
                definition.type,
                definition.schemaVersion) == nullptr
            || candidate.FindEntityDefinition(definition.source) == nullptr
            || candidate.FindEntityDefinition(definition.target) == nullptr)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::DefinitionLayoutMissing,
                definition.canonicalName,
                "Relation Definition has no compiled layout or endpoint"
            );
            return false;
        }
        candidate.relationDefinitions_.push_back({
            definition.id,
            definition.type,
            definition.schemaVersion,
            definition.source,
            definition.target
        });
    }
    std::sort(
        candidate.relationDefinitions_.begin(),
        candidate.relationDefinitions_.end(),
        [](const CompiledRelationDefinition& first,
           const CompiledRelationDefinition& second)
        {
            return first.id < second.id;
        }
    );
    candidate.RebuildRelationDefinitionIndex();

    candidate.spawnDefinitions_.reserve(selection.spawns.size());
    for (MechanismSpawnDefinitionId selectedSpawn : selection.spawns)
    {
        const MechanismSpawnDefinition& spawn =
            *mechanismSpawns.Find(selectedSpawn);
        const MechanismDefinition* sourceDefinition = definitions.Find(
            spawn.definition
        );
        const CompiledMechanismDefinition* compiledDefinition =
            candidate.FindDefinition(spawn.definition);
        if (sourceDefinition == nullptr || compiledDefinition == nullptr)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::SpawnDefinitionMissing,
                spawn.canonicalName,
                "Spawn has no compiled Mechanism Definition"
            );
            return false;
        }
        const CompiledMechanismLayout* layout = candidate.FindLayout(
            sourceDefinition->type,
            sourceDefinition->schemaVersion
        );
        if (layout == nullptr)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::SpawnDefinitionMissing,
                spawn.canonicalName,
                "Spawn has no compiled Mechanism Layout"
            );
            return false;
        }
        CompiledMechanismSpawnDefinition compiled;
        compiled.id = spawn.id;
        compiled.definition = spawn.definition;
        compiled.count = spawn.count;
        compiled.initialValues.resize(layout->fields.size());
        compiled.initialRoles.resize(layout->roles.size());
        for (const auto& field : spawn.initialFields)
        {
            const auto slot = layout->fieldSlotsByName.find(field.first);
            if (slot == layout->fieldSlotsByName.end())
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::SpawnFieldMissing,
                    spawn.canonicalName,
                    "Spawn field has no compiled Slot"
                );
                return false;
            }
            compiled.initialValues[slot->second.value] = field.second;
        }
        for (const auto& role : spawn.initialRoles)
        {
            const auto slot = layout->roleSlotsByName.find(role.first);
            if (slot == layout->roleSlotsByName.end())
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::SpawnRoleMissing,
                    spawn.canonicalName,
                    "Spawn role has no compiled Slot"
                );
                return false;
            }
            compiled.initialRoles[slot->second.value] = role.second;
        }
        candidate.spawnDefinitions_.push_back(std::move(compiled));
    }
    std::sort(
        candidate.spawnDefinitions_.begin(),
        candidate.spawnDefinitions_.end(),
        [](const CompiledMechanismSpawnDefinition& first,
           const CompiledMechanismSpawnDefinition& second)
        {
            return first.id < second.id;
        }
    );
    for (const auto& selectedCapability : selection.capabilities)
    {
        candidate.capabilities_.push_back(*capabilityContracts.Find(
            selectedCapability.first,
            selectedCapability.second
        ));
    }
    std::sort(
        candidate.capabilities_.begin(),
        candidate.capabilities_.end(),
        [](const RuntimeCapabilityContract& first,
           const RuntimeCapabilityContract& second)
        {
            if (first.id != second.id)
            {
                return first.id < second.id;
            }
            return first.version < second.version;
        }
    );
    candidate.RebuildSpawnDefinitionIndex();
    candidate.RebuildCapabilityIndex();
    RuntimeCapabilityResolver capabilityResolver;
    candidate.algorithmCapabilityBindings_.reserve(
        selection.algorithms.size()
    );
    candidate.algorithms_.reserve(selection.algorithms.size());
    for (const auto& selectedAlgorithm : selection.algorithms)
    {
        const AlgorithmDescriptor& algorithm = *algorithms.Find(
            selectedAlgorithm.first,
            selectedAlgorithm.second
        );
        CompiledAlgorithmCapabilityBinding binding;
        binding.algorithm = algorithm.id;
        binding.algorithmVersion = algorithm.version;
        for (const CapabilityRequirement& requirement
            : algorithm.requiredCapabilities)
        {
            ResolvedCapabilityContract resolved;
            if (capabilityResolver.Resolve(
                    requirement,
                    capabilityContracts,
                    packageLock,
                    resolved) != CapabilityResolveResult::Resolved)
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::IntegrityValidationFailed,
                    algorithm.canonicalName,
                    "Algorithm Capability binding could not be resolved"
                );
                return false;
            }
            const auto slot = candidate.capabilityIndex_.find({
                resolved.capability.value,
                resolved.version
            });
            if (slot == candidate.capabilityIndex_.end()
                || slot->second > std::numeric_limits<std::uint32_t>::max())
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::SlotCapacityExceeded,
                    algorithm.canonicalName,
                    "Capability binding exceeds Runtime Slot capacity"
                );
                return false;
            }
            binding.capabilities.push_back(CapabilityBindingSlotId{
                static_cast<std::uint32_t>(slot->second)
            });
        }
        candidate.algorithmCapabilityBindings_.push_back(
            std::move(binding)
        );
        candidate.algorithms_.push_back(algorithm);
    }
    std::sort(
        candidate.algorithms_.begin(),
        candidate.algorithms_.end(),
        [](const AlgorithmDescriptor& first,
           const AlgorithmDescriptor& second)
        {
            return first.id != second.id
                ? first.id < second.id
                : first.version < second.version;
        }
    );
    candidate.RebuildAlgorithmIndex();
    candidate.RebuildAlgorithmCapabilityIndex();
    std::map<AlgorithmCompilationKey, CachedAlgorithmCompilation>
        compiledPrograms;
    for (const CompiledMechanismDefinition& definition
        : candidate.definitions_)
    {
        if (!definition.algorithm)
        {
            continue;
        }
        const AlgorithmDescriptor* algorithm = candidate.FindAlgorithm(
            definition.algorithm,
            definition.algorithmVersion
        );
        if (algorithm == nullptr
            || (algorithm->backend != AlgorithmBackend::Declarative
                && algorithm->backend != AlgorithmBackend::Script))
        {
            continue;
        }
        const AlgorithmCompilationKey compilationKey{
            definition.algorithm, definition.algorithmVersion,
            definition.type, definition.schemaVersion
        };
        const auto cached = compiledPrograms.find(compilationKey);
        if (cached != compiledPrograms.end())
        {
            if (cached->second.controlledScript)
            {
                CompiledControlledScriptProgram program =
                    candidate.controlledScriptPrograms_[cached->second.index];
                program.definition = definition.id;
                candidate.controlledScriptPrograms_.push_back(std::move(program));
            }
            else
            {
                CompiledAlgorithmProgram program =
                    candidate.algorithmPrograms_[cached->second.index];
                program.definition = definition.id;
                candidate.algorithmPrograms_.push_back(std::move(program));
            }
            ++report.statistics.programReuseCount;
            continue;
        }
        const CompiledMechanismLayout* layout = candidate.FindLayout(
            definition.type,
            definition.schemaVersion
        );
        if (layout == nullptr)
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::AlgorithmProgramMissing,
                algorithm->canonicalName,
                "Semantic IR has no invocation Mechanism layout"
            );
            return false;
        }
        AlgorithmSemanticProgram resolvedSemanticProgram;
        AlgorithmSemanticBuildReport resolvedSemanticReport;
        ++report.statistics.semanticResolveCount;
        if (!ResolveAlgorithmSemanticProgram(
                *selection.semanticPrograms.at({
                    definition.algorithm, definition.algorithmVersion}),
                *layout,
                candidate,
                resolvedSemanticProgram,
                resolvedSemanticReport,
                semanticResolutionCache.get()))
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                algorithm->canonicalName,
                resolvedSemanticReport.issues.empty()
                    ? "Semantic IR resolution failed"
                    : resolvedSemanticReport.issues.front().message,
                resolvedSemanticReport.issues.empty() ? AlgorithmSourceSpan{} : resolvedSemanticReport.issues.front().sourceSpan
            );
            return false;
        }
        if (algorithm->semanticProgram)
        {
            CompiledAlgorithmProgram program;
            program.definition = definition.id;
            program.algorithm = definition.algorithm;
            program.algorithmVersion = definition.algorithmVersion;
            program.semanticProgram =
                std::make_shared<const AlgorithmSemanticProgram>(
                    std::move(resolvedSemanticProgram)
                );
            compiledPrograms.emplace(compilationKey,
                CachedAlgorithmCompilation{candidate.algorithmPrograms_.size(), false});
            candidate.algorithmPrograms_.push_back(std::move(program));
            continue;
        }
        ++report.statistics.legacyLowerCount;
        if (algorithm->backend == AlgorithmBackend::Script)
        {
            if (layout == nullptr
                || !IsValidControlledScriptProgram(
                    algorithm->script,
                    algorithm->entryPoints))
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::AlgorithmProgramMissing,
                    algorithm->canonicalName,
                    "Controlled Script has no valid source program"
                );
                return false;
            }

            CompiledControlledScriptProgram program;
            program.definition = definition.id;
            program.algorithm = definition.algorithm;
            program.algorithmVersion = definition.algorithmVersion;
            for (std::size_t stateIndex = 0;
                stateIndex < resolvedSemanticProgram.state.size();
                ++stateIndex)
            {
                const ControlledScriptStateDefinition& sourceState =
                    resolvedSemanticProgram.state[stateIndex];
                program.stateSlotsByName.emplace(
                    sourceState.name,
                    static_cast<std::uint32_t>(stateIndex)
                );
                program.initialState.push_back(sourceState.initialValue);
            }
            if (ControlledScriptStateFootprint(program.initialState)
                > algorithm->executionPolicy.scriptMemoryLimitBytes)
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::AlgorithmProgramBudgetExceeded,
                    algorithm->canonicalName,
                    "Controlled Script initial state exceeds its memory quota"
                );
                return false;
            }

            // Lowers one Controlled Script `Transact` action to a declarative
            // bytecode instruction. Mirrors the declarative lowering below;
            // the RUNTIME half is genuinely shared -- both VMs execute the
            // result through runtime::EmitBytecodeTransaction -- so the two
            // backends cannot drift in behaviour, only (harmlessly) in which
            // compile diagnostic fires first.
            const auto lowerTransact =
                [&](const AlgorithmInstructionDefinition& src,
                    AlgorithmBytecodeInstruction& out) -> bool
            {
                // Before anything can fail, so a half-lowered instruction
                // still says where it came from.
                out.sourceSpan = src.sourceSpan;
                for (const AlgorithmConditionDefinition& sourceCondition
                    : src.conditions)
                {
                    CompiledAlgorithmCondition condition;
                    condition.kind = sourceCondition.kind;
                    condition.value = sourceCondition.value;
                    condition.queryKind = sourceCondition.queryKind;
                    condition.queryType = sourceCondition.queryType;
                    condition.minimumCount = sourceCondition.minimumCount;
                    condition.eventType = sourceCondition.eventType;
                    condition.rngStream = sourceCondition.rngStream;
                    condition.rngOffset = sourceCondition.rngOffset;
                    condition.rngModulo = sourceCondition.rngModulo;
                    condition.rngEquals = sourceCondition.rngEquals;
                    if (sourceCondition.kind
                        == AlgorithmConditionKind::Compare)
                    {
                        condition.compare = sourceCondition.compare;
                        if (!LowerReadPath(
                                sourceCondition.left,
                                *layout,
                                candidate.layouts_,
                                candidate.componentLayouts_,
                                candidate.relationLayouts_,
                                algorithm->canonicalName,
                                report,
                                condition.left)
                            || !LowerReadPath(
                                sourceCondition.right,
                                *layout,
                                candidate.layouts_,
                                candidate.componentLayouts_,
                                candidate.relationLayouts_,
                                algorithm->canonicalName,
                                report,
                                condition.right))
                        {
                            return false;
                        }
                    }
                    else if (sourceCondition.kind
                        == AlgorithmConditionKind::SelfFieldEquals)
                    {
                        const auto conditionField =
                            layout->fieldSlotsByName.find(sourceCondition.field);
                        if (conditionField == layout->fieldSlotsByName.end()
                            || !MechanismValueMatchesSchema(
                                layout->fields[conditionField->second.value],
                                sourceCondition.value))
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "controlled script condition references an "
                                "invalid field"
                            );
                            return false;
                        }
                        condition.field = conditionField->second;
                    }
                    out.conditions.push_back(std::move(condition));
                }
                switch (src.kind)
                {
                case AlgorithmInstructionKind::CancelEventsByType:
                    out.opcode = AlgorithmBytecodeOpcode::CancelEventsByType;
                    out.eventType = src.eventType;
                    return true;
                case AlgorithmInstructionKind::SetFieldComputed:
                case AlgorithmInstructionKind::AddFieldComputed:
                {
                    // Controlled Script reaches computed assignment through
                    // the same Transact lowering the declarative backend uses,
                    // so the two backends stay equivalent (memo 4.1 item 9c).
                    const auto target =
                        layout->fieldSlotsByName.find(src.field);
                    if (target == layout->fieldSlotsByName.end())
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "computed assignment names an unknown field"
                        );
                        return false;
                    }
                    const MechanismValueKind destination =
                        layout->fields[target->second.value].kind;
                    if (!LowerReadPath(
                            src.left,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            out.left))
                    {
                        return false;
                    }
                    out.hasRight = src.hasRight;
                    if (src.hasRight
                        && !LowerReadPath(
                            src.right,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            out.right))
                    {
                        return false;
                    }
                    if (!ComputedAssignmentAcceptsKind(
                            destination,
                            out.left.valueKind,
                            src.hasRight
                                || src.kind
                                    == AlgorithmInstructionKind::
                                        AddFieldComputed)
                        || (src.hasRight
                            && !ComputedAssignmentAcceptsKind(
                                destination,
                                out.right.valueKind,
                                true)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "computed assignment value kind is incompatible "
                            "with its destination field"
                        );
                        return false;
                    }
                    out.binaryOperator = src.binaryOperator;
                    out.field = target->second;
                    out.opcode = src.kind
                            == AlgorithmInstructionKind::SetFieldComputed
                        ? AlgorithmBytecodeOpcode::SetFieldComputed
                        : AlgorithmBytecodeOpcode::AddFieldComputed;
                    return true;
                }
                case AlgorithmInstructionKind::TransitionLifecycle:
                    out.opcode = AlgorithmBytecodeOpcode::TransitionLifecycle;
                    out.lifecycle = src.lifecycle;
                    return true;
                case AlgorithmInstructionKind::CreateEntity:
                    if (candidate.FindEntityDefinition(src.entityDefinition)
                        == nullptr)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "create_entity references an unknown definition"
                        );
                        return false;
                    }
                    out.opcode = AlgorithmBytecodeOpcode::CreateEntity;
                    out.entityDefinition = src.entityDefinition;
                    return true;
                case AlgorithmInstructionKind::AddRelation:
                {
                    const bool relationKnown = std::any_of(
                        candidate.relationLayouts_.begin(),
                        candidate.relationLayouts_.end(),
                        [&src](const CompiledRelationLayout& relation)
                        {
                            return relation.type == src.relationType;
                        }
                    );
                    if (!relationKnown)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "add_relation references an unknown schema"
                        );
                        return false;
                    }
                    out.opcode = AlgorithmBytecodeOpcode::AddRelation;
                    out.relationType = src.relationType;
                    out.sourceEntity = src.sourceEntity;
                    out.targetEntity = src.targetEntity;
                    return true;
                }
                case AlgorithmInstructionKind::RemoveRelation:
                    out.opcode = AlgorithmBytecodeOpcode::RemoveRelation;
                    out.relation = src.relation;
                    return true;
                case AlgorithmInstructionKind::SpawnMechanism:
                    if (candidate.FindSpawnDefinition(src.spawn) == nullptr)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "spawn_mechanism references an unknown spawn"
                        );
                        return false;
                    }
                    out.opcode = AlgorithmBytecodeOpcode::SpawnMechanism;
                    out.spawn = src.spawn;
                    return true;
                case AlgorithmInstructionKind::ScheduleEvent:
                    if (src.dueTickOffset == 0)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "schedule_event requires a positive tick delay"
                        );
                        return false;
                    }
                    out.opcode = AlgorithmBytecodeOpcode::ScheduleEvent;
                    out.eventType = src.eventType;
                    out.dueTickOffset = src.dueTickOffset;
                    out.priority = src.priority;
                    out.payload = src.payload;
                    return true;
                case AlgorithmInstructionKind::CancelEvent:
                    out.opcode = AlgorithmBytecodeOpcode::CancelEvent;
                    out.eventSequence = src.eventSequence;
                    return true;
                case AlgorithmInstructionKind::CreateRngStream:
                    out.opcode = AlgorithmBytecodeOpcode::CreateRngStream;
                    out.rngStream = src.rngStream;
                    out.rngSeed = src.rngSeed;
                    return true;
                case AlgorithmInstructionKind::AdvanceRngStream:
                    out.opcode = AlgorithmBytecodeOpcode::AdvanceRngStream;
                    out.rngStream = src.rngStream;
                    out.rngCount = src.rngCount;
                    return true;
                case AlgorithmInstructionKind::SetComponentField:
                case AlgorithmInstructionKind::SetComponentFieldComputed:
                {
                    const bool computed = src.kind
                        == AlgorithmInstructionKind::SetComponentFieldComputed;
                    const CompiledEntityDefinition* ownerDefinition = nullptr;
                    for (const CompiledEntityDefinition& entity
                        : candidate.entityDefinitions_)
                    {
                        if (StableEntityId(entity.id) == src.entity)
                        {
                            ownerDefinition = &entity;
                            break;
                        }
                    }
                    const CompiledEntityComponentDefinition* component = nullptr;
                    if (ownerDefinition != nullptr)
                    {
                        for (const CompiledEntityComponentDefinition& entry
                            : ownerDefinition->components)
                        {
                            if (entry.type == src.component)
                            {
                                component = &entry;
                                break;
                            }
                        }
                    }
                    const CompiledComponentLayout* componentLayout =
                        component == nullptr
                        ? nullptr
                        : candidate.FindComponentLayout(
                            component->type,
                            component->schemaVersion
                        );
                    const auto componentField = componentLayout == nullptr
                        ? std::map<std::string, ComponentFieldSlotId>::
                            const_iterator{}
                        : componentLayout->fieldSlotsByName.find(
                            src.componentField
                        );
                    // The literal form checks the value against the schema
                    // here. The computed form has no value yet, so what is
                    // checked instead is that the destination can hold an
                    // arithmetic result at all -- the same rule the computed
                    // Mechanism field assignment applies.
                    if (componentLayout == nullptr
                        || componentField
                            == componentLayout->fieldSlotsByName.end()
                        || (!computed
                            && !MechanismValueMatchesSchema(
                                componentLayout->fields[
                                    componentField->second.value],
                                src.operand)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_component_field references an invalid target"
                        );
                        return false;
                    }
                    out.entity = src.entity;
                    out.component = src.component;
                    out.componentField = componentField->second;
                    if (!computed)
                    {
                        out.opcode =
                            AlgorithmBytecodeOpcode::SetComponentFieldConstant;
                        out.operand = src.operand;
                        return true;
                    }
                    const MechanismValueKind destination =
                        componentLayout->fields[
                            componentField->second.value].kind;
                    if (!LowerReadPath(
                            src.left,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            out.left))
                    {
                        return false;
                    }
                    out.hasRight = src.hasRight;
                    if (src.hasRight
                        && !LowerReadPath(
                            src.right,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            out.right))
                    {
                        return false;
                    }
                    if (!ComputedAssignmentAcceptsKind(
                            destination,
                            out.left.valueKind,
                            src.hasRight)
                        || (src.hasRight
                            && !ComputedAssignmentAcceptsKind(
                                destination,
                                out.right.valueKind,
                                true)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "computed Component value kind is incompatible "
                            "with its destination field"
                        );
                        return false;
                    }
                    out.binaryOperator = src.binaryOperator;
                    out.componentFieldKind = destination;
                    out.opcode =
                        AlgorithmBytecodeOpcode::SetComponentFieldComputed;
                    return true;
                }
                case AlgorithmInstructionKind::SetComponentFieldByRole:
                case AlgorithmInstructionKind::SetComponentFieldByRoleComputed:
                {
                    const bool computed = src.kind
                        == AlgorithmInstructionKind::
                            SetComponentFieldByRoleComputed;
                    const auto roleSlot =
                        layout->roleSlotsByName.find(src.targetRoleName);
                    if (roleSlot == layout->roleSlotsByName.end())
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_component_field names an unknown role"
                        );
                        return false;
                    }
                    // The slot has to hold Entities. A Mechanism Instance
                    // reference has no Components, so writing one would fail
                    // at run time on every single invocation.
                    if (layout->roles[roleSlot->second.value].referenceKind
                        != MechanismReferenceKind::Entity)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_component_field requires a role that "
                            "references Entities"
                        );
                        return false;
                    }
                    // Resolved by type alone, which is exact because a
                    // composed Ruleset selects one version per Component Type
                    // (ComponentSchemaVersionAmbiguous). Which Entity ends up
                    // in the slot is a Content decision, so there is no Entity
                    // Definition to check the field against here -- the
                    // Component schema is the contract both sides share.
                    const CompiledComponentLayout* componentLayout = nullptr;
                    for (const CompiledComponentLayout& compiled
                        : candidate.componentLayouts_)
                    {
                        if (compiled.type == src.component)
                        {
                            componentLayout = &compiled;
                            break;
                        }
                    }
                    const auto componentField = componentLayout == nullptr
                        ? std::map<std::string, ComponentFieldSlotId>::
                            const_iterator{}
                        : componentLayout->fieldSlotsByName.find(
                            src.componentField
                        );
                    if (componentLayout == nullptr
                        || componentField
                            == componentLayout->fieldSlotsByName.end()
                        || (!computed
                            && !MechanismValueMatchesSchema(
                                componentLayout->fields[
                                    componentField->second.value],
                                src.operand)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_component_field references an invalid target"
                        );
                        return false;
                    }
                    out.targetRoleSlot = roleSlot->second;
                    out.component = src.component;
                    out.componentField = componentField->second;
                    if (!computed)
                    {
                        out.opcode = AlgorithmBytecodeOpcode::
                            SetComponentFieldByRoleConstant;
                        out.operand = src.operand;
                        return true;
                    }
                    const MechanismValueKind destination =
                        componentLayout->fields[
                            componentField->second.value].kind;
                    if (!LowerReadPath(
                            src.left,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            out.left))
                    {
                        return false;
                    }
                    out.hasRight = src.hasRight;
                    if (src.hasRight
                        && !LowerReadPath(
                            src.right,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            out.right))
                    {
                        return false;
                    }
                    if (!ComputedAssignmentAcceptsKind(
                            destination,
                            out.left.valueKind,
                            src.hasRight)
                        || (src.hasRight
                            && !ComputedAssignmentAcceptsKind(
                                destination,
                                out.right.valueKind,
                                true)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "computed Component value kind is incompatible "
                            "with its destination field"
                        );
                        return false;
                    }
                    out.binaryOperator = src.binaryOperator;
                    out.componentFieldKind = destination;
                    out.opcode = AlgorithmBytecodeOpcode::
                        SetComponentFieldByRoleComputed;
                    return true;
                }
                case AlgorithmInstructionKind::InvokeCapability:
                {
                    if (src.dueTickOffset == 0)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "invoke_capability requires a positive tick delay"
                        );
                        return false;
                    }
                    const CapabilityId capabilityId = StableCapabilityId(
                        src.capabilityName
                    );
                    const RuntimeCapabilityContract* resolved = nullptr;
                    for (const RuntimeCapabilityContract& contract
                        : candidate.capabilities_)
                    {
                        if (contract.id != capabilityId
                            || !src.capabilityVersions.Contains(
                                contract.version))
                        {
                            continue;
                        }
                        if (resolved == nullptr
                            || contract.version > resolved->version)
                        {
                            resolved = &contract;
                        }
                    }
                    if (resolved == nullptr)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "invoke_capability references a Capability version "
                            "that is not part of the composed Ruleset"
                        );
                        return false;
                    }
                    MechanismRoleSlotId targetRoleSlot;
                    if (!src.targetRoleName.empty())
                    {
                        const auto roleSlot = layout->roleSlotsByName.find(
                            src.targetRoleName
                        );
                        if (roleSlot == layout->roleSlotsByName.end())
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "invoke_capability target_role has no compiled "
                                "role slot on the invoking Definition: "
                                    + src.targetRoleName
                            );
                            return false;
                        }
                        targetRoleSlot = roleSlot->second;
                    }
                    out.opcode = AlgorithmBytecodeOpcode::InvokeCapability;
                    out.capability = capabilityId;
                    out.capabilityVersion = resolved->version;
                    out.targetRoleSlot = targetRoleSlot;
                    out.capabilityDeliveryType =
                        CapabilityDeliveryEventType(src.capabilityName);
                    out.dueTickOffset = src.dueTickOffset;
                    out.priority = src.priority;
                    out.payload = src.payload;
                    out.payloadComputed = src.payloadComputed;
                    if (src.payloadComputed
                        && !LowerReadPath(
                            src.payloadSource,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            out.payloadSource))
                    {
                        return false;
                    }
                    return true;
                }
                case AlgorithmInstructionKind::SetField:
                case AlgorithmInstructionKind::AddField:
                    break;
                }

                const auto actionField = layout->fieldSlotsByName.find(
                    src.field
                );
                if (actionField == layout->fieldSlotsByName.end())
                {
                    AddIssue(
                        report,
                        RuntimeCompileIssueCode::AlgorithmProgramFieldMissing,
                        algorithm->canonicalName,
                        "controlled script field has no compiled Runtime Slot: "
                            + src.field
                    );
                    return false;
                }
                out.field = actionField->second;
                out.operand = src.operand;
                out.operandFromPayload = src.operandFromPayload;
                const MechanismFieldSchema& actionSchema =
                    layout->fields[actionField->second.value];
                if (src.kind == AlgorithmInstructionKind::SetField)
                {
                    if (!out.operandFromPayload
                        && !MechanismValueMatchesSchema(
                            actionSchema,
                            out.operand))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_field value violates the target field schema"
                        );
                        return false;
                    }
                    out.opcode = AlgorithmBytecodeOpcode::SetFieldConstant;
                    return true;
                }
                if (out.operandFromPayload)
                {
                    if (actionSchema.kind == MechanismValueKind::Integer)
                    {
                        out.opcode =
                            AlgorithmBytecodeOpcode::AddIntegerConstant;
                        return true;
                    }
                    if (actionSchema.kind == MechanismValueKind::Decimal)
                    {
                        out.opcode =
                            AlgorithmBytecodeOpcode::AddDecimalConstant;
                        return true;
                    }
                    AddIssue(
                        report,
                        RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                        algorithm->canonicalName,
                        "add_field from_payload requires a numeric field"
                    );
                    return false;
                }
                if (actionSchema.kind == MechanismValueKind::Integer
                    && out.operand.Kind() == MechanismValueKind::Integer)
                {
                    out.opcode = AlgorithmBytecodeOpcode::AddIntegerConstant;
                    return true;
                }
                if (actionSchema.kind == MechanismValueKind::Decimal
                    && (out.operand.Kind() == MechanismValueKind::Decimal
                        || out.operand.Kind() == MechanismValueKind::Integer))
                {
                    if (out.operand.Kind() == MechanismValueKind::Integer)
                    {
                        out.operand = MechanismValue(
                            static_cast<double>(
                                std::get<std::int64_t>(out.operand.data))
                        );
                    }
                    out.opcode = AlgorithmBytecodeOpcode::AddDecimalConstant;
                    return true;
                }
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                    algorithm->canonicalName,
                    "add_field requires a compatible numeric field"
                );
                return false;
            };

            for (const auto& sourceStage : resolvedSemanticProgram.stages)
            {
                std::vector<ControlledScriptInstruction> bytecode;
                bytecode.reserve(sourceStage.second.size());
                for (const AlgorithmSemanticStatement& sourceStatement
                    : sourceStage.second)
                {
                    ControlledScriptInstructionDefinition source;
                    if (sourceStatement.kind
                        == AlgorithmSemanticStatementKind::Effect)
                    {
                        source.kind =
                            ControlledScriptInstructionKind::Transact;
                        if (!MaterializeAlgorithmEffectBlock(
                                sourceStatement.effectBlock,
                                source.action))
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "Controlled Script Semantic Effect could not "
                                "be materialized"
                            );
                            return false;
                        }
                    }
                    else
                    {
                        source.kind = sourceStatement.control.kind;
                        source.state = sourceStatement.control.state;
                        source.field = sourceStatement.control.field;
                        source.operand = sourceStatement.control.operand;
                        source.lifecycle = sourceStatement.control.lifecycle;
                        source.targetInstruction =
                            sourceStatement.control.targetInstruction;
                        source.sourceSpan = sourceStatement.sourceSpan;
                    }
                    ControlledScriptInstruction instruction;
                    instruction.operand = source.operand;
                    instruction.lifecycle = source.lifecycle;
                    instruction.targetInstruction = source.targetInstruction;
                    const auto state = program.stateSlotsByName.find(
                        source.state
                    );
                    const auto field = layout->fieldSlotsByName.find(
                        source.field
                    );
                    switch (source.kind)
                    {
                    case ControlledScriptInstructionKind::Transact:
                        if (!lowerTransact(source.action, instruction.transact))
                        {
                            return false;
                        }
                        if (sourceStatement.effectBlock.effects.size() != 1
                            || sourceStatement.effectBlock.effects.front().kind
                                != AlgorithmSemanticEffectKind::
                                    CompatibilityInstruction)
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "Controlled Script transaction did not normalize "
                                "to one compatibility Effect"
                            );
                            return false;
                        }
                        {
                            AlgorithmSemanticEffectBlock block =
                                sourceStatement.effectBlock;
                            block.effects.front().compiledOperation =
                                std::make_shared<const AlgorithmBytecodeInstruction>(
                                    instruction.transact);
                            block.effects.front().resolved = true;
                            instruction.semanticEffectBlock =
                                std::make_shared<const AlgorithmSemanticEffectBlock>(
                                    std::move(block));
                            instruction.semanticContextSlotCount =
                                resolvedSemanticProgram.contextSlotCount;
                        }
                        instruction.opcode = ControlledScriptOpcode::Transact;
                        break;
                    case ControlledScriptInstructionKind::SetState:
                        if (state == program.stateSlotsByName.end()
                            || source.operand.Kind()
                                != program.initialState[state->second].Kind())
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "set_state violates its persistent state type"
                            );
                            return false;
                        }
                        instruction.opcode =
                            ControlledScriptOpcode::SetStateConstant;
                        instruction.stateSlot = state->second;
                        break;
                    case ControlledScriptInstructionKind::AddState:
                        if (state == program.stateSlotsByName.end())
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "add_state references an unknown state slot"
                            );
                            return false;
                        }
                        instruction.stateSlot = state->second;
                        if (program.initialState[state->second].Kind()
                                == MechanismValueKind::Integer
                            && source.operand.Kind()
                                == MechanismValueKind::Integer)
                        {
                            instruction.opcode = ControlledScriptOpcode::
                                AddStateIntegerConstant;
                        }
                        else if (program.initialState[state->second].Kind()
                                == MechanismValueKind::Decimal
                            && (source.operand.Kind()
                                    == MechanismValueKind::Decimal
                                || source.operand.Kind()
                                    == MechanismValueKind::Integer))
                        {
                            if (instruction.operand.Kind()
                                == MechanismValueKind::Integer)
                            {
                                instruction.operand = MechanismValue(
                                    static_cast<double>(std::get<std::int64_t>(
                                        instruction.operand.data
                                    ))
                                );
                            }
                            instruction.opcode = ControlledScriptOpcode::
                                AddStateDecimalConstant;
                        }
                        else
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "add_state requires a compatible numeric state"
                            );
                            return false;
                        }
                        break;
                    case ControlledScriptInstructionKind::SetField:
                    case ControlledScriptInstructionKind::AddField:
                        if (field == layout->fieldSlotsByName.end())
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramFieldMissing,
                                algorithm->canonicalName,
                                "Controlled Script references an unknown field"
                            );
                            return false;
                        }
                        instruction.field = field->second;
                        if (source.kind
                            == ControlledScriptInstructionKind::SetField)
                        {
                            if (!MechanismValueMatchesSchema(
                                    layout->fields[field->second.value],
                                    source.operand))
                            {
                                AddIssue(
                                    report,
                                    RuntimeCompileIssueCode::
                                        AlgorithmProgramOperandInvalid,
                                    algorithm->canonicalName,
                                    "set_field violates the target field schema"
                                );
                                return false;
                            }
                            instruction.opcode = ControlledScriptOpcode::
                                SetFieldConstant;
                        }
                        else if (layout->fields[field->second.value].kind
                                == MechanismValueKind::Integer
                            && source.operand.Kind()
                                == MechanismValueKind::Integer)
                        {
                            instruction.opcode = ControlledScriptOpcode::
                                AddFieldIntegerConstant;
                        }
                        else if (layout->fields[field->second.value].kind
                                == MechanismValueKind::Decimal
                            && (source.operand.Kind()
                                    == MechanismValueKind::Decimal
                                || source.operand.Kind()
                                    == MechanismValueKind::Integer))
                        {
                            if (instruction.operand.Kind()
                                == MechanismValueKind::Integer)
                            {
                                instruction.operand = MechanismValue(
                                    static_cast<double>(std::get<std::int64_t>(
                                        instruction.operand.data
                                    ))
                                );
                            }
                            instruction.opcode = ControlledScriptOpcode::
                                AddFieldDecimalConstant;
                        }
                        else
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "add_field requires a compatible numeric field"
                            );
                            return false;
                        }
                        break;
                    case ControlledScriptInstructionKind::TransitionLifecycle:
                        instruction.opcode = ControlledScriptOpcode::
                            TransitionLifecycle;
                        break;
                    case ControlledScriptInstructionKind::Jump:
                        instruction.opcode = ControlledScriptOpcode::Jump;
                        break;
                    case ControlledScriptInstructionKind::JumpIfStateEquals:
                        if (state == program.stateSlotsByName.end()
                            || source.operand.Kind()
                                != program.initialState[state->second].Kind())
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "jump_if_state_equals violates its state type"
                            );
                            return false;
                        }
                        instruction.opcode = ControlledScriptOpcode::
                            JumpIfStateEquals;
                        instruction.stateSlot = state->second;
                        break;
                    case ControlledScriptInstructionKind::Yield:
                        instruction.opcode = ControlledScriptOpcode::Yield;
                        break;
                    case ControlledScriptInstructionKind::Halt:
                        instruction.opcode = ControlledScriptOpcode::Halt;
                        break;
                    }
                    bytecode.push_back(std::move(instruction));
                }
                program.stages.emplace(
                    sourceStage.first,
                    std::move(bytecode)
                );
            }
            compiledPrograms.emplace(compilationKey,
                CachedAlgorithmCompilation{candidate.controlledScriptPrograms_.size(), true});
            candidate.controlledScriptPrograms_.push_back(
                std::move(program)
            );
            continue;
        }
        if (layout == nullptr
            || !IsValidAlgorithmProgram(
                algorithm->program,
                algorithm->entryPoints))
        {
            AddIssue(
                report,
                RuntimeCompileIssueCode::AlgorithmProgramMissing,
                algorithm->canonicalName,
                "Declarative Algorithm has no valid source program"
            );
            return false;
        }

        CompiledAlgorithmProgram program;
        program.definition = definition.id;
        program.algorithm = definition.algorithm;
        program.algorithmVersion = definition.algorithmVersion;
        for (auto& sourceStage : resolvedSemanticProgram.stages)
        {
            if (sourceStage.second.size()
                > algorithm->executionPolicy.instructionBudget)
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::
                        AlgorithmProgramBudgetExceeded,
                    algorithm->canonicalName,
                    "Declarative stage exceeds its instruction budget"
                );
                return false;
            }
            std::vector<AlgorithmBytecodeInstruction> bytecode;
            bytecode.reserve(sourceStage.second.size());
            for (const AlgorithmSemanticStatement& sourceStatement
                : sourceStage.second)
            {
                if (sourceStatement.kind
                    != AlgorithmSemanticStatementKind::Effect)
                {
                    AddIssue(
                        report,
                        RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                        algorithm->canonicalName,
                        "Declarative Semantic IR contains a control statement"
                    );
                    return false;
                }
                AlgorithmInstructionDefinition sourceInstruction;
                if (!MaterializeAlgorithmEffectBlock(
                        sourceStatement.effectBlock,
                        sourceInstruction))
                {
                    AddIssue(
                        report,
                        RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                        algorithm->canonicalName,
                        "Declarative Semantic Effect could not be materialized"
                    );
                    return false;
                }
                AlgorithmBytecodeInstruction instruction;
                instruction.sourceSpan = sourceInstruction.sourceSpan;
                for (const AlgorithmConditionDefinition& sourceCondition
                    : sourceInstruction.conditions)
                {
                    CompiledAlgorithmCondition condition;
                    condition.kind = sourceCondition.kind;
                    condition.value = sourceCondition.value;
                    condition.queryKind = sourceCondition.queryKind;
                    condition.queryType = sourceCondition.queryType;
                    condition.minimumCount = sourceCondition.minimumCount;
                    condition.eventType = sourceCondition.eventType;
                    condition.rngStream = sourceCondition.rngStream;
                    condition.rngOffset = sourceCondition.rngOffset;
                    condition.rngModulo = sourceCondition.rngModulo;
                    condition.rngEquals = sourceCondition.rngEquals;
                    if (sourceCondition.kind
                        == AlgorithmConditionKind::Compare)
                    {
                        condition.compare = sourceCondition.compare;
                        if (!LowerReadPath(
                                sourceCondition.left,
                                *layout,
                                candidate.layouts_,
                                candidate.componentLayouts_,
                                candidate.relationLayouts_,
                                algorithm->canonicalName,
                                report,
                                condition.left)
                            || !LowerReadPath(
                                sourceCondition.right,
                                *layout,
                                candidate.layouts_,
                                candidate.componentLayouts_,
                                candidate.relationLayouts_,
                                algorithm->canonicalName,
                                report,
                                condition.right))
                        {
                            return false;
                        }
                    }
                    else if (sourceCondition.kind
                        == AlgorithmConditionKind::SelfFieldEquals)
                    {
                        const auto field = layout->fieldSlotsByName.find(
                            sourceCondition.field
                        );
                        if (field == layout->fieldSlotsByName.end()
                            || !MechanismValueMatchesSchema(
                                layout->fields[field->second.value],
                                sourceCondition.value))
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "declarative condition references an invalid field"
                            );
                            return false;
                        }
                        condition.field = field->second;
                    }
                    instruction.conditions.push_back(std::move(condition));
                }
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::CancelEventsByType)
                {
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::CancelEventsByType;
                    instruction.eventType = sourceInstruction.eventType;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }

                if (sourceInstruction.kind
                        == AlgorithmInstructionKind::SetFieldComputed
                    || sourceInstruction.kind
                        == AlgorithmInstructionKind::AddFieldComputed)
                {
                    const auto target = layout->fieldSlotsByName.find(
                        sourceInstruction.field
                    );
                    if (target == layout->fieldSlotsByName.end())
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "computed assignment names an unknown field"
                        );
                        return false;
                    }
                    const MechanismValueKind destination =
                        layout->fields[target->second.value].kind;
                    if (!LowerReadPath(
                            sourceInstruction.left,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            instruction.left))
                    {
                        return false;
                    }
                    instruction.hasRight = sourceInstruction.hasRight;
                    if (sourceInstruction.hasRight
                        && !LowerReadPath(
                            sourceInstruction.right,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            instruction.right))
                    {
                        return false;
                    }
                    if (!ComputedAssignmentAcceptsKind(
                            destination,
                            instruction.left.valueKind,
                            sourceInstruction.hasRight
                                || sourceInstruction.kind
                                    == AlgorithmInstructionKind::
                                        AddFieldComputed)
                        || (sourceInstruction.hasRight
                            && !ComputedAssignmentAcceptsKind(
                                destination,
                                instruction.right.valueKind,
                                true)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "computed assignment value kind is incompatible "
                            "with its destination field"
                        );
                        return false;
                    }
                    instruction.binaryOperator =
                        sourceInstruction.binaryOperator;
                    instruction.field = target->second;
                    instruction.opcode = sourceInstruction.kind
                            == AlgorithmInstructionKind::SetFieldComputed
                        ? AlgorithmBytecodeOpcode::SetFieldComputed
                        : AlgorithmBytecodeOpcode::AddFieldComputed;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }

                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::TransitionLifecycle)
                {
                    instruction.opcode = AlgorithmBytecodeOpcode::
                        TransitionLifecycle;
                    instruction.lifecycle = sourceInstruction.lifecycle;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }

                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::CreateEntity)
                {
                    if (candidate.FindEntityDefinition(
                            sourceInstruction.entityDefinition) == nullptr)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "create_entity references an unknown definition"
                        );
                        return false;
                    }
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::CreateEntity;
                    instruction.entityDefinition =
                        sourceInstruction.entityDefinition;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                        == AlgorithmInstructionKind::SetComponentField
                    || sourceInstruction.kind
                        == AlgorithmInstructionKind::SetComponentFieldComputed)
                {
                    const bool computed = sourceInstruction.kind
                        == AlgorithmInstructionKind::SetComponentFieldComputed;
                    const CompiledEntityDefinition* ownerDefinition = nullptr;
                    for (const CompiledEntityDefinition& entity
                        : candidate.entityDefinitions_)
                    {
                        if (StableEntityId(entity.id)
                            == sourceInstruction.entity)
                        {
                            ownerDefinition = &entity;
                            break;
                        }
                    }
                    const CompiledEntityComponentDefinition* component =
                        nullptr;
                    if (ownerDefinition != nullptr)
                    {
                        for (const CompiledEntityComponentDefinition& entry
                            : ownerDefinition->components)
                        {
                            if (entry.type == sourceInstruction.component)
                            {
                                component = &entry;
                                break;
                            }
                        }
                    }
                    const CompiledComponentLayout* componentLayout =
                        component == nullptr
                        ? nullptr
                        : candidate.FindComponentLayout(
                            component->type,
                            component->schemaVersion
                        );
                    const auto componentField = componentLayout == nullptr
                        ? std::map<std::string, ComponentFieldSlotId>::
                            const_iterator{}
                        : componentLayout->fieldSlotsByName.find(
                            sourceInstruction.componentField
                        );
                    // The literal form checks the value against the schema
                    // here. The computed form has no value yet, so what is
                    // checked instead is that the destination can hold an
                    // arithmetic result at all.
                    if (componentLayout == nullptr
                        || componentField
                            == componentLayout->fieldSlotsByName.end()
                        || (!computed
                            && !MechanismValueMatchesSchema(
                                componentLayout->fields[
                                    componentField->second.value],
                                sourceInstruction.operand)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_component_field references an invalid target"
                        );
                        return false;
                    }
                    instruction.entity = sourceInstruction.entity;
                    instruction.component = sourceInstruction.component;
                    instruction.componentField = componentField->second;
                    if (!computed)
                    {
                        instruction.opcode = AlgorithmBytecodeOpcode::
                            SetComponentFieldConstant;
                        instruction.operand = sourceInstruction.operand;
                        bytecode.push_back(std::move(instruction));
                        continue;
                    }
                    const MechanismValueKind destination =
                        componentLayout->fields[
                            componentField->second.value].kind;
                    if (!LowerReadPath(
                            sourceInstruction.left,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            instruction.left))
                    {
                        return false;
                    }
                    instruction.hasRight = sourceInstruction.hasRight;
                    if (sourceInstruction.hasRight
                        && !LowerReadPath(
                            sourceInstruction.right,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            instruction.right))
                    {
                        return false;
                    }
                    if (!ComputedAssignmentAcceptsKind(
                            destination,
                            instruction.left.valueKind,
                            sourceInstruction.hasRight)
                        || (sourceInstruction.hasRight
                            && !ComputedAssignmentAcceptsKind(
                                destination,
                                instruction.right.valueKind,
                                true)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "computed Component value kind is incompatible "
                            "with its destination field"
                        );
                        return false;
                    }
                    instruction.binaryOperator =
                        sourceInstruction.binaryOperator;
                    instruction.componentFieldKind = destination;
                    instruction.opcode = AlgorithmBytecodeOpcode::
                        SetComponentFieldComputed;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::AddRelation)
                {
                    const bool relationKnown = std::any_of(
                        candidate.relationLayouts_.begin(),
                        candidate.relationLayouts_.end(),
                        [&sourceInstruction](
                            const CompiledRelationLayout& relation)
                        {
                            return relation.type
                                == sourceInstruction.relationType;
                        }
                    );
                    if (!relationKnown)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "add_relation references an unknown schema"
                        );
                        return false;
                    }
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::AddRelation;
                    instruction.relationType = sourceInstruction.relationType;
                    instruction.sourceEntity = sourceInstruction.sourceEntity;
                    instruction.targetEntity = sourceInstruction.targetEntity;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::RemoveRelation)
                {
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::RemoveRelation;
                    instruction.relation = sourceInstruction.relation;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::SpawnMechanism)
                {
                    if (candidate.FindSpawnDefinition(
                            sourceInstruction.spawn) == nullptr)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "spawn_mechanism references an unknown spawn"
                        );
                        return false;
                    }
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::SpawnMechanism;
                    instruction.spawn = sourceInstruction.spawn;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::ScheduleEvent)
                {
                    if (sourceInstruction.dueTickOffset == 0)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "schedule_event requires a positive tick delay"
                        );
                        return false;
                    }
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::ScheduleEvent;
                    instruction.eventType = sourceInstruction.eventType;
                    instruction.dueTickOffset =
                        sourceInstruction.dueTickOffset;
                    instruction.priority = sourceInstruction.priority;
                    instruction.payload = sourceInstruction.payload;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::CancelEvent)
                {
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::CancelEvent;
                    instruction.eventSequence =
                        sourceInstruction.eventSequence;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::CreateRngStream)
                {
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::CreateRngStream;
                    instruction.rngStream = sourceInstruction.rngStream;
                    instruction.rngSeed = sourceInstruction.rngSeed;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::AdvanceRngStream)
                {
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::AdvanceRngStream;
                    instruction.rngStream = sourceInstruction.rngStream;
                    instruction.rngCount = sourceInstruction.rngCount;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                        == AlgorithmInstructionKind::SetComponentFieldByRole
                    || sourceInstruction.kind
                        == AlgorithmInstructionKind::
                            SetComponentFieldByRoleComputed)
                {
                    const bool computed = sourceInstruction.kind
                        == AlgorithmInstructionKind::
                            SetComponentFieldByRoleComputed;
                    const auto roleSlot = layout->roleSlotsByName.find(
                        sourceInstruction.targetRoleName
                    );
                    if (roleSlot == layout->roleSlotsByName.end())
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_component_field names an unknown role"
                        );
                        return false;
                    }
                    // The slot has to hold Entities. A Mechanism Instance
                    // reference has no Components, so writing one would fail
                    // at run time on every single invocation.
                    if (layout->roles[roleSlot->second.value].referenceKind
                        != MechanismReferenceKind::Entity)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_component_field requires a role that "
                            "references Entities"
                        );
                        return false;
                    }
                    // Resolved by Component type alone, which is exact
                    // because a composed Ruleset selects one version per
                    // Component Type (ComponentSchemaVersionAmbiguous). Which
                    // Entity lands in the slot is a Content decision; the
                    // Component schema is the contract the Mechanism and the
                    // Content share, and it is the only thing a reusable
                    // mechanism may depend on.
                    const CompiledComponentLayout* componentLayout = nullptr;
                    for (const CompiledComponentLayout& compiled
                        : candidate.componentLayouts_)
                    {
                        if (compiled.type == sourceInstruction.component)
                        {
                            componentLayout = &compiled;
                            break;
                        }
                    }
                    const auto componentField = componentLayout == nullptr
                        ? std::map<std::string, ComponentFieldSlotId>::
                            const_iterator{}
                        : componentLayout->fieldSlotsByName.find(
                            sourceInstruction.componentField
                        );
                    if (componentLayout == nullptr
                        || componentField
                            == componentLayout->fieldSlotsByName.end()
                        || (!computed
                            && !MechanismValueMatchesSchema(
                                componentLayout->fields[
                                    componentField->second.value],
                                sourceInstruction.operand)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_component_field references an invalid target"
                        );
                        return false;
                    }
                    instruction.targetRoleSlot = roleSlot->second;
                    instruction.component = sourceInstruction.component;
                    instruction.componentField = componentField->second;
                    if (!computed)
                    {
                        instruction.opcode = AlgorithmBytecodeOpcode::
                            SetComponentFieldByRoleConstant;
                        instruction.operand = sourceInstruction.operand;
                        bytecode.push_back(std::move(instruction));
                        continue;
                    }
                    const MechanismValueKind destination =
                        componentLayout->fields[
                            componentField->second.value].kind;
                    if (!LowerReadPath(
                            sourceInstruction.left,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            instruction.left))
                    {
                        return false;
                    }
                    instruction.hasRight = sourceInstruction.hasRight;
                    if (sourceInstruction.hasRight
                        && !LowerReadPath(
                            sourceInstruction.right,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            instruction.right))
                    {
                        return false;
                    }
                    if (!ComputedAssignmentAcceptsKind(
                            destination,
                            instruction.left.valueKind,
                            sourceInstruction.hasRight)
                        || (sourceInstruction.hasRight
                            && !ComputedAssignmentAcceptsKind(
                                destination,
                                instruction.right.valueKind,
                                true)))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "computed Component value kind is incompatible "
                            "with its destination field"
                        );
                        return false;
                    }
                    instruction.binaryOperator =
                        sourceInstruction.binaryOperator;
                    instruction.componentFieldKind = destination;
                    instruction.opcode = AlgorithmBytecodeOpcode::
                        SetComponentFieldByRoleComputed;
                    bytecode.push_back(std::move(instruction));
                    continue;
                }
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::InvokeCapability)
                {
                    if (sourceInstruction.dueTickOffset == 0)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "invoke_capability requires a positive tick delay"
                        );
                        return false;
                    }
                    const CapabilityId capabilityId = StableCapabilityId(
                        sourceInstruction.capabilityName
                    );
                    const RuntimeCapabilityContract* resolved = nullptr;
                    for (const RuntimeCapabilityContract& contract
                        : candidate.capabilities_)
                    {
                        if (contract.id != capabilityId
                            || !sourceInstruction.capabilityVersions.Contains(
                                contract.version))
                        {
                            continue;
                        }
                        if (resolved == nullptr
                            || contract.version > resolved->version)
                        {
                            resolved = &contract;
                        }
                    }
                    if (resolved == nullptr)
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "invoke_capability references a Capability version "
                            "that is not part of the composed Ruleset"
                        );
                        return false;
                    }
                    MechanismRoleSlotId targetRoleSlot;
                    if (!sourceInstruction.targetRoleName.empty())
                    {
                        const auto roleSlot = layout->roleSlotsByName.find(
                            sourceInstruction.targetRoleName
                        );
                        if (roleSlot == layout->roleSlotsByName.end())
                        {
                            AddIssue(
                                report,
                                RuntimeCompileIssueCode::
                                    AlgorithmProgramOperandInvalid,
                                algorithm->canonicalName,
                                "invoke_capability target_role has no compiled "
                                "role slot on the invoking Definition: "
                                    + sourceInstruction.targetRoleName
                            );
                            return false;
                        }
                        targetRoleSlot = roleSlot->second;
                    }
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::InvokeCapability;
                    instruction.capability = capabilityId;
                    instruction.capabilityVersion = resolved->version;
                    instruction.targetRoleSlot = targetRoleSlot;
                    instruction.capabilityDeliveryType =
                        CapabilityDeliveryEventType(
                            sourceInstruction.capabilityName
                        );
                    instruction.dueTickOffset =
                        sourceInstruction.dueTickOffset;
                    instruction.priority = sourceInstruction.priority;
                    instruction.payload = sourceInstruction.payload;
                    instruction.payloadComputed =
                        sourceInstruction.payloadComputed;
                    if (sourceInstruction.payloadComputed
                        && !LowerReadPath(
                            sourceInstruction.payloadSource,
                            *layout,
                            candidate.layouts_,
                            candidate.componentLayouts_,
                            candidate.relationLayouts_,
                            algorithm->canonicalName,
                            report,
                            instruction.payloadSource))
                    {
                        return false;
                    }
                    bytecode.push_back(std::move(instruction));
                    continue;
                }

                const auto field = layout->fieldSlotsByName.find(
                    sourceInstruction.field
                );
                if (field == layout->fieldSlotsByName.end())
                {
                    AddIssue(
                        report,
                        RuntimeCompileIssueCode::AlgorithmProgramFieldMissing,
                        algorithm->canonicalName,
                        "Algorithm field has no compiled Runtime Slot: "
                            + sourceInstruction.field
                    );
                    return false;
                }
                instruction.field = field->second;
                instruction.operand = sourceInstruction.operand;
                instruction.operandFromPayload =
                    sourceInstruction.operandFromPayload;
                const MechanismFieldSchema& fieldSchema =
                    layout->fields[field->second.value];
                if (sourceInstruction.kind
                    == AlgorithmInstructionKind::SetField)
                {
                    if (!instruction.operandFromPayload
                        && !MechanismValueMatchesSchema(
                            fieldSchema,
                            instruction.operand))
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "set_field value violates the target field schema"
                        );
                        return false;
                    }
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::SetFieldConstant;
                }
                else if (instruction.operandFromPayload)
                {
                    if (fieldSchema.kind == MechanismValueKind::Integer)
                    {
                        instruction.opcode =
                            AlgorithmBytecodeOpcode::AddIntegerConstant;
                    }
                    else if (fieldSchema.kind == MechanismValueKind::Decimal)
                    {
                        instruction.opcode =
                            AlgorithmBytecodeOpcode::AddDecimalConstant;
                    }
                    else
                    {
                        AddIssue(
                            report,
                            RuntimeCompileIssueCode::
                                AlgorithmProgramOperandInvalid,
                            algorithm->canonicalName,
                            "add_field from_payload requires a numeric field"
                        );
                        return false;
                    }
                }
                else if (fieldSchema.kind == MechanismValueKind::Integer
                    && instruction.operand.Kind()
                        == MechanismValueKind::Integer)
                {
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::AddIntegerConstant;
                }
                else if (fieldSchema.kind == MechanismValueKind::Decimal
                    && (instruction.operand.Kind()
                            == MechanismValueKind::Decimal
                        || instruction.operand.Kind()
                            == MechanismValueKind::Integer))
                {
                    if (instruction.operand.Kind()
                        == MechanismValueKind::Integer)
                    {
                        instruction.operand = MechanismValue(
                            static_cast<double>(std::get<std::int64_t>(
                                instruction.operand.data
                            ))
                        );
                    }
                    instruction.opcode =
                        AlgorithmBytecodeOpcode::AddDecimalConstant;
                }
                else
                {
                    AddIssue(
                        report,
                        RuntimeCompileIssueCode::
                            AlgorithmProgramOperandInvalid,
                        algorithm->canonicalName,
                        "add_field requires a compatible numeric field"
                    );
                    return false;
                }
                bytecode.push_back(std::move(instruction));
            }
            if (bytecode.size() != sourceStage.second.size())
            {
                AddIssue(
                    report,
                    RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                    algorithm->canonicalName,
                    "Declarative compatibility lowering changed statement count"
                );
                return false;
            }
            for (std::size_t index = 0; index < bytecode.size(); ++index)
            {
                AlgorithmSemanticStatement& statement =
                    sourceStage.second[index];
                if (statement.kind != AlgorithmSemanticStatementKind::Effect
                    || statement.effectBlock.effects.size() != 1
                    || statement.effectBlock.effects.front().kind
                        != AlgorithmSemanticEffectKind::
                            CompatibilityInstruction)
                {
                    AddIssue(
                        report,
                        RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                        algorithm->canonicalName,
                        "Declarative instruction did not normalize to one "
                        "compatibility Effect"
                    );
                    return false;
                }
                statement.effectBlock.effects.front().compiledOperation =
                    std::make_shared<const AlgorithmBytecodeInstruction>(
                        bytecode[index]);
                statement.effectBlock.effects.front().resolved = true;
            }
            program.stages.emplace(
                sourceStage.first,
                std::move(bytecode)
            );
        }
        program.semanticProgram =
            std::make_shared<const AlgorithmSemanticProgram>(
                std::move(resolvedSemanticProgram));
        compiledPrograms.emplace(compilationKey,
            CachedAlgorithmCompilation{candidate.algorithmPrograms_.size(), false});
        candidate.algorithmPrograms_.push_back(std::move(program));
    }
    std::sort(
        candidate.algorithmPrograms_.begin(),
        candidate.algorithmPrograms_.end(),
        [](const CompiledAlgorithmProgram& first,
           const CompiledAlgorithmProgram& second)
        {
            return first.definition < second.definition;
        }
    );
    std::sort(
        candidate.controlledScriptPrograms_.begin(),
        candidate.controlledScriptPrograms_.end(),
        [](const CompiledControlledScriptProgram& first,
           const CompiledControlledScriptProgram& second)
        {
            return first.definition < second.definition;
        }
    );
    candidate.RebuildAlgorithmProgramIndex();
    candidate.RebuildControlledScriptProgramIndex();
    candidate.frozen_ = true;
    for (ContextProgramId id : ruleset.requiredContextPrograms)
    {
        const auto& definition = *contextPrograms->Find(id);
        CompiledContextProgram signature;
        signature.id = id;
        signature.subject = definition.subject;
        signature.entries.emplace_back();
        signature.entries.front().transaction.effects.subject = definition.subject;
        candidate.contextPrograms_.emplace(id, std::move(signature));
    }
    const auto compileContext = [&](ContextProgramId id) {
        const auto& definition = *contextPrograms->Find(id);
        CompiledContextProgram compiled;
        compiled.id = id;
        compiled.subject = definition.subject;
        compiled.sourceSpan = definition.sourceSpan;
        compiled.metadata = definition.metadata;
        compiled.admitOnSchedule = definition.admitOnSchedule;
        AlgorithmSemanticBuildReport predicateReport;
        AlgorithmSemanticQueryPredicate precondition;
        if (!ResolveQuerySemanticPredicate(definition.precondition, definition.subject,
                candidate, precondition, predicateReport))
        {
            if (predicateReport.issues.empty())
                report.issues.push_back({RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                    definition.canonicalName, "Context precondition resolution failed without a detailed issue", definition.sourceSpan});
            for (const auto& issue : predicateReport.issues)
                report.issues.push_back({RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                    definition.canonicalName, issue.message, issue.sourceSpan});
            return false;
        }
        compiled.sharedPrecondition = std::make_shared<const AlgorithmSemanticQueryPredicate>(std::move(precondition));
        for (const auto& predicate : definition.predicates)
        {
            AlgorithmSemanticQueryPredicate resolved;
            if (!ResolveQuerySemanticPredicate(predicate.predicate, definition.subject,
                    candidate, resolved, predicateReport))
            {
                if (predicateReport.issues.empty())
                    report.issues.push_back({RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                        definition.canonicalName + "::" + predicate.name, "Context predicate resolution failed without a detailed issue", definition.sourceSpan});
                for (const auto& issue : predicateReport.issues)
                    report.issues.push_back({RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                        definition.canonicalName + "::" + predicate.name, issue.message, issue.sourceSpan});
                return false;
            }
            compiled.predicates.emplace(predicate.id, std::move(resolved));
        }
        for (const auto& entry : definition.entries)
        {
            CompiledContextEntry compiledEntry;
            compiledEntry.id = entry.id;
            AlgorithmSemanticBuildReport semanticReport;
            if (!ResolveContextSemanticEffects(entry.effects,
                    definition.subject, candidate, compiledEntry.transaction.effects, semanticReport,
                    semanticResolutionCache.get()))
            {
                if (semanticReport.issues.empty())
                    report.issues.push_back({RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                        definition.canonicalName, "Context Effect resolution failed without a detailed issue", definition.sourceSpan});
                for (const auto& issue : semanticReport.issues)
                    report.issues.push_back({RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                        definition.canonicalName, issue.message, issue.sourceSpan});
                return false;
            }
            for (auto& issue : semanticReport.unavailableOptionalCalls)
                report.unavailableOptionalCalls.push_back({RuntimeCompileIssueCode::OptionalContextNotSelected,
                    definition.canonicalName, std::move(issue.message), issue.sourceSpan});
            compiledEntry.transaction.sharedPrecondition = compiled.sharedPrecondition;
            compiledEntry.transaction.catalogFingerprint = candidate.Fingerprint();
            compiledEntry.transaction.resolved = true;
            compiled.entries.push_back(std::move(compiledEntry));
        }
        candidate.contextPrograms_.insert_or_assign(id, std::move(compiled));
        return true;
    };
    const std::set<ContextProgramId> required(requestedRuleset.requiredContextPrograms.begin(),
        requestedRuleset.requiredContextPrograms.end());
    const auto canReport = [&](ContextProgramId id) {
        return !required.count(id) && contextPrograms->Find(id)->reportUnavailable;
    };
    for (ContextProgramId id : ruleset.requiredContextPrograms)
    {
        const auto firstIssue = report.issues.size();
        if (compileContext(id)) continue;
        if (!canReport(id) || report.issues.size() == firstIssue) return false;
        report.unavailableContexts.emplace(id, std::move(report.issues[firstIssue]));
        report.issues.resize(firstIssue);
    }
    if (!report.unavailableContexts.empty())
    {
        std::map<ContextProgramId, std::set<ContextProgramId>> callers;
        std::vector<ContextProgramId> unavailable;
        for (const auto& [id, program] : candidate.contextPrograms_)
        {
            if (report.unavailableContexts.count(id))
            {
                unavailable.push_back(id);
                continue;
            }
            std::vector<const AlgorithmSemanticEffectBlock*> pending;
            std::set<const AlgorithmSemanticResolvedTemplate*> visited;
            for (const auto& entry : program.entries) pending.push_back(&entry.transaction.effects.block);
            while (!pending.empty())
            {
                const auto* block = pending.back();
                pending.pop_back();
                for (const auto& nested : block->blocks) pending.push_back(&nested);
                const auto& call = block->templateCall;
                if (call && call->program && visited.insert(call->program.get()).second)
                    pending.push_back(&call->program->body);
                for (const auto& effect : block->effects)
                    if (effect.kind == AlgorithmSemanticEffectKind::CallContext)
                        callers[effect.contextProgram].insert(id);
            }
        }
        while (!unavailable.empty())
        {
            const auto target = unavailable.back();
            unavailable.pop_back();
            candidate.contextPrograms_.erase(target);
            for (const auto caller : callers[target])
            {
                if (report.unavailableContexts.count(caller)) continue;
                const auto& definition = *contextPrograms->Find(caller);
                RuntimeCompileIssue issue{RuntimeCompileIssueCode::AlgorithmProgramOperandInvalid,
                    definition.canonicalName, "unavailable context target: " + contextPrograms->Find(target)->canonicalName,
                    definition.sourceSpan};
                if (!canReport(caller))
                {
                    report.issues.push_back(std::move(issue));
                    return false;
                }
                report.unavailableContexts.emplace(caller, std::move(issue));
                unavailable.push_back(caller);
            }
        }
        auto& selected = ruleset.requiredContextPrograms;
        selected.erase(std::remove_if(selected.begin(), selected.end(),
            [&](ContextProgramId id) { return report.unavailableContexts.count(id); }), selected.end());
        candidate.fingerprint_ = ComputeRulesetFingerprint(ruleset, packageLock, sourceLock);
        for (auto& [id, program] : candidate.contextPrograms_)
            for (auto& entry : program.entries) entry.transaction.catalogFingerprint = candidate.Fingerprint();
    }
    if (!ruleset.requiredContextNamespaces.empty())
    {
        std::map<std::string, std::vector<const ContextProgramDefinition*>> namespaces;
        for (const auto& name : ruleset.requiredContextNamespaces) namespaces.try_emplace(name);
        for (const auto& [id, compiled] : candidate.contextPrograms_)
        {
            const auto* definition = contextPrograms->Find(id);
            const auto& name = definition->canonicalName;
            const auto separator = name.find("::");
            if (separator == std::string::npos) continue;
            const auto target = namespaces.find(name.substr(0, separator));
            if (target != namespaces.end()) target->second.push_back(definition);
        }
        for (auto& [name, selected] : namespaces)
        {
            std::sort(selected.begin(), selected.end(), [](const auto* first, const auto* second) {
                const auto& from = first->sourceSpan.begin;
                const auto& to = second->sourceSpan.begin;
                return std::tie(from.source, from.offset, first->canonicalName)
                    < std::tie(to.source, to.offset, second->canonicalName);
            });
            MechanismValue::List identities;
            identities.reserve(selected.size());
            for (const auto* definition : selected)
                identities.emplace_back(definition->canonicalName.substr(name.size() + 2));
            candidate.contextIdentities_.emplace(name, MechanismValue(std::move(identities)));
        }
    }
    candidate.requiredScriptEntries_.assign(selection.requiredScriptEntries.begin(), selection.requiredScriptEntries.end());
    candidate.usesScriptMap_ = selection.usesScriptMap;
    ReleaseTemplateSources(candidate);
    candidate.RebuildStaticFieldIndexes();
    output = std::move(candidate);
    return true;
}

// The frozen catalog executes resolved IR only. Each resolved template call
// still pointed at its authored definition -- whole body included -- and
// each descriptor kept its authored program, which pinned every source
// template once more. Executing a call reads a definition's identity,
// parameter types, call-depth cost and defining span, so calls now point at
// one small header per definition (pointer identity, which the executor's
// cycle check relies on, is preserved: one header per definition across the
// catalog), and the descriptors drop their authored programs.
void RuntimeCompiler::ReleaseTemplateSources(FrozenRuntimeCatalog& candidate)
{
    std::map<const AlgorithmSemanticEffectTemplate*,
        std::shared_ptr<const AlgorithmSemanticEffectTemplate>> headers;
    std::set<const AlgorithmSemanticResolvedTemplate*> visited;
    const auto header = [&](const std::shared_ptr<const AlgorithmSemanticEffectTemplate>& definition) {
        auto& slot = headers[definition.get()];
        if (!slot)
        {
            auto copy = std::make_shared<AlgorithmSemanticEffectTemplate>();
            copy->identity = definition->identity;
            copy->expandedCalls = definition->expandedCalls;
            copy->parameterTypes = definition->parameterTypes;
            copy->contextProgramBody = definition->contextProgramBody;
            copy->body.sourceSpan = definition->body.sourceSpan;
            copy->runtimeHeader = true;
            slot = std::move(copy);
        }
        return slot;
    };
    // Calls are owned through non-const pointers even inside shared,
    // const-qualified programs, so their definition can be swapped in place.
    
    const auto visitBlock = [&](
    const AlgorithmSemanticEffectBlock& root) -> void
    {
        std::vector<const AlgorithmSemanticEffectBlock*> pending{
        &root
    };
    while (!pending.empty())
    {
        const auto* block = pending.back();
        pending.pop_back();
        for (auto it = block->blocks.rbegin();
             it != block->blocks.rend(); ++it)
        {
            pending.push_back(&*it);
        }
        if (const auto& call = block->templateCall)
        {
            if (call->definition
                && !call->definition->runtimeHeader)
            {
                call->definition =
                    header(call->definition);
            }

            if (call->program
                && visited.insert(call->program.get()).second)
            {
                pending.push_back(
                    &call->program->body
                );
            }
        }
    }
};
    for (const auto& program : candidate.algorithmPrograms_)
        if (program.semanticProgram)
            for (const auto& stage : program.semanticProgram->stages)
                for (const auto& statement : stage.second) visitBlock(statement.effectBlock);
    for (const auto& entry : candidate.contextPrograms_)
        for (const auto& compiled : entry.second.entries)
            visitBlock(compiled.transaction.effects.block);
    for (AlgorithmDescriptor& algorithm : candidate.algorithms_)
        algorithm.semanticProgram.reset();
}

}
