#include "query_evaluator.hpp"

#include <limits>

#include "algorithm_execution_budget.hpp"
#include "fixed_point.hpp"
#include "read_path.hpp"
#include "semantic_algorithm_executor.hpp"
#include "world_query_snapshot.hpp"

namespace dillen::runtime {

namespace {

QueryEvaluationResult Reject(
    QueryEvaluationStatus status,
    std::string message,
    const source::SourceSpan& declaration
)
{
    QueryEvaluationResult output;
    output.status = status;
    output.message = std::move(message);
    output.span = declaration;
    return output;
}

bool PopulateNumeric(QueryEvaluationResult& output)
{
    if (output.items.size() != 1)
    {
        return true;
    }
    const kernel::MechanismValue& value = output.items.front().value;
    if (const auto* integer = std::get_if<std::int64_t>(&value.data))
    {
        const kernel::FixedPointValue converted =
            kernel::IntegerToInternal(*integer);
        if (!converted)
        {
            return false;
        }
        output.scaled = converted.scaled;
        return true;
    }
    if (const auto* decimal = std::get_if<double>(&value.data))
    {
        const kernel::FixedPointValue converted =
            kernel::DecimalToInternal(*decimal);
        if (!converted)
        {
            return false;
        }
        output.scaled = converted.scaled;
    }
    return true;
}

bool HandleScopedMissing(
    const kernel::CompiledQueryBinding& binding,
    std::string message,
    QueryEvaluationResult& failure
)
{
    if (binding.missing == kernel::QueryMissingPolicy::Skip)
    {
        return true;
    }
    failure = Reject(
        binding.missing == kernel::QueryMissingPolicy::Empty
            ? QueryEvaluationStatus::Empty
            : QueryEvaluationStatus::Fault,
        std::move(message),
        binding.declaration);
    return false;
}

QueryEvaluationResult HandleTerminalMissing(
    const kernel::CompiledQueryBinding& binding,
    std::string message
)
{
    if (binding.missing == kernel::QueryMissingPolicy::Skip)
    {
        return Reject(
            QueryEvaluationStatus::Missing,
            std::move(message),
            binding.declaration);
    }
    if (binding.missing == kernel::QueryMissingPolicy::Fault)
    {
        return Reject(
            QueryEvaluationStatus::Fault,
            std::move(message),
            binding.declaration);
    }
    QueryEvaluationResult output;
    output.status = QueryEvaluationStatus::Empty;
    output.message = std::move(message);
    output.span = binding.declaration;
    output.valueKind = binding.valueKind;
    return output;
}

kernel::MechanismValue ScopeSubjectValue(
    const SemanticScopeSubject& subject
)
{
    if (subject.kind == kernel::AlgorithmSemanticScopeSubjectKind::Value)
    {
        return subject.value;
    }
    kernel::MechanismReferenceKind kind =
        kernel::MechanismReferenceKind::Custom;
    switch (subject.kind)
    {
    case kernel::AlgorithmSemanticScopeSubjectKind::Entity:
        kind = kernel::MechanismReferenceKind::Entity;
        break;
    case kernel::AlgorithmSemanticScopeSubjectKind::Relation:
        kind = kernel::MechanismReferenceKind::Relation;
        break;
    case kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance:
        kind = kernel::MechanismReferenceKind::MechanismInstance;
        break;
    case kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition:
        kind = kernel::MechanismReferenceKind::StaticDefinition;
        break;
    case kernel::AlgorithmSemanticScopeSubjectKind::Value:
        break;
    }
    return kernel::MechanismValue(kernel::MechanismReference{
        kind,
        subject.type,
        subject.id
    });
}

// Reads one value off one subject the Scope selected, appending to `output`.
//
// Deliberately the SAME terminals the scope-less path uses below -- an entity
// read path, a Mechanism field slot, a Static Definition field slot. A Scope
// changes how many subjects there are, not what reading one means.
bool ReadScopeSubject(
    const kernel::CompiledQueryBinding& binding,
    const WorldQuerySnapshot& query,
    const kernel::FrozenRuntimeCatalog& catalog,
    const SemanticScopeSubject& value,
    AlgorithmExecutionBudget& budget,
    QueryEvaluationResult& output,
    QueryEvaluationResult& failure
)
{
    if (binding.terminal == kernel::QueryTerminalKind::GraphDistance)
    {
        if (!budget.Consume())
        {
            failure = Reject(QueryEvaluationStatus::BudgetExceeded,
                "Graph distance Query exceeded the instruction budget", binding.declaration);
            return false;
        }
        double distance = 0.0;
        if (!value.graphDistance || !kernel::InternalToStorage(*value.graphDistance, distance))
        {
            failure = Reject(QueryEvaluationStatus::Fault,
                "Graph distance Query has no representable path distance", binding.declaration);
            return false;
        }
        output.items.push_back({value, kernel::MechanismValue(distance)});
        ++output.visited;
        return true;
    }
    if (binding.terminal == kernel::QueryTerminalKind::ScopeValue)
    {
        switch (value.kind)
        {
        case kernel::AlgorithmSemanticScopeSubjectKind::Entity:
        {
            const world::EntityRecord* entity = query.Entities().Find(
                kernel::EntityId{value.id});
            if (entity == nullptr)
            {
                return HandleScopedMissing(
                    binding, "Scoped Entity is absent", failure);
            }
            if (value.type != 0 && value.type != entity->type.value)
            {
                failure = Reject(
                    QueryEvaluationStatus::Fault,
                    "Scoped Entity does not match its reference type",
                    binding.declaration);
                return false;
            }
            break;
        }
        case kernel::AlgorithmSemanticScopeSubjectKind::Relation:
        {
            const world::RelationRecord* relation = query.Relations().Find(
                kernel::RelationId{value.id});
            if (relation == nullptr)
            {
                return HandleScopedMissing(
                    binding, "Scoped Relation is absent", failure);
            }
            if (value.type != 0 && value.type != relation->type.value)
            {
                failure = Reject(
                    QueryEvaluationStatus::Fault,
                    "Scoped Relation does not match its reference type",
                    binding.declaration);
                return false;
            }
            break;
        }
        case kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance:
        {
            const kernel::MechanismInstance* instance =
                query.Mechanisms().Find(
                    kernel::MechanismInstanceId{value.id});
            if (instance == nullptr)
            {
                return HandleScopedMissing(
                    binding, "Scoped Mechanism instance is absent", failure);
            }
            if (value.type != 0 && value.type != instance->type.value)
            {
                failure = Reject(
                    QueryEvaluationStatus::Fault,
                    "Scoped Mechanism instance does not match its reference "
                    "type",
                    binding.declaration);
                return false;
            }
            break;
        }
        case kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition:
        {
            const kernel::CompiledStaticDefinition* definition =
                catalog.FindStaticDefinition(
                    kernel::StaticDefinitionId{value.id});
            if (definition == nullptr)
            {
                return HandleScopedMissing(
                    binding, "Scoped Static Definition is absent", failure);
            }
            if (value.type != 0 && value.type != definition->type.value)
            {
                failure = Reject(
                    QueryEvaluationStatus::Fault,
                    "Scoped Static Definition does not match its reference "
                    "type",
                    binding.declaration);
                return false;
            }
            break;
        }
        case kernel::AlgorithmSemanticScopeSubjectKind::Value:
            break;
        }
        output.items.push_back({value, ScopeSubjectValue(value)});
        ++output.visited;
        return true;
    }
    switch (value.kind)
    {
    case kernel::AlgorithmSemanticScopeSubjectKind::Entity:
    {
        const ReadPathResult read = EvaluateSubjectReadPath(
            binding.entityPath,
            query,
            kernel::EntityId{value.id},
            budget
        );
        if (!read)
        {
            if (read.status == ReadPathStatus::BudgetExceeded)
            {
                failure = Reject(
                    QueryEvaluationStatus::BudgetExceeded,
                    read.message,
                    binding.declaration);
                return false;
            }
            if (read.status == ReadPathStatus::TargetMissing)
            {
                return HandleScopedMissing(
                    binding, read.message, failure);
            }
            if (read.status == ReadPathStatus::Empty)
            {
                failure = Reject(
                    QueryEvaluationStatus::Empty,
                    read.message,
                    binding.declaration);
                return false;
            }
            failure = Reject(
                QueryEvaluationStatus::Fault,
                read.message,
                binding.declaration);
            return false;
        }
        output.items.push_back({value, read.value});
        output.visited += read.visited;
        return true;
    }
    case kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance:
    {
        const kernel::MechanismInstance* instance = query.Mechanisms().Find(
            kernel::MechanismInstanceId{value.id});
        if (instance == nullptr)
        {
            return HandleScopedMissing(
                binding, "Scoped Mechanism instance is absent", failure);
        }
        if (instance->type != binding.mechanismType
            || instance->schemaVersion != binding.mechanismVersion)
        {
            failure = Reject(
                QueryEvaluationStatus::Fault,
                "Scoped Mechanism instance does not match the terminal layout",
                binding.declaration);
            return false;
        }
        const kernel::MechanismValue* field = query.Mechanisms().FindField(
            kernel::MechanismInstanceId{value.id},
            binding.mechanismField
        );
        if (field == nullptr)
        {
            return HandleScopedMissing(
                binding, "Scoped Mechanism field is absent", failure);
        }
        output.items.push_back({value, *field});
        ++output.visited;
        return true;
    }
    case kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition:
    {
        const kernel::CompiledStaticDefinition* definition =
            catalog.FindStaticDefinition(
                kernel::StaticDefinitionId{value.id});
        if (definition == nullptr)
        {
            return HandleScopedMissing(
                binding, "Scoped Static Definition is absent", failure);
        }
        if (definition->type != binding.staticDefinitionType)
        {
            failure = Reject(
                QueryEvaluationStatus::Fault,
                "Scoped Static Definition does not match the terminal layout",
                binding.declaration);
            return false;
        }
        const kernel::MechanismValue* field =
            catalog.FindStaticDefinitionValue(
                kernel::StaticDefinitionId{value.id},
                binding.staticDefinitionField
            );
        if (field == nullptr)
        {
            return HandleScopedMissing(
                binding, "Scoped Static Definition field is absent", failure);
        }
        output.items.push_back({value, *field});
        ++output.visited;
        return true;
    }
    default:
        failure = Reject(
            QueryEvaluationStatus::Fault,
            "Query Binding's Scope yielded a subject with no terminal",
            binding.declaration);
        return false;
    }
}

std::optional<QueryEvaluationResult> ResolveQueryRoot(
    const kernel::CompiledQueryBinding& binding,
    const WorldQuerySnapshot& query,
    const kernel::FrozenRuntimeCatalog& catalog,
    QuerySubject subject,
    SemanticScopeSubject& root
)
{
    root.id = subject.id;
    switch (binding.subject)
    {
    case kernel::QuerySubjectKind::Entity:
    {
        const auto* entity = query.Entities().Find(kernel::EntityId{subject.id});
        if (!entity) return HandleTerminalMissing(binding, "Entity Query subject does not exist");
        if (binding.subjectEntityType && entity->type != *binding.subjectEntityType)
            return Reject(QueryEvaluationStatus::Fault, "Entity Query subject has the wrong declared type", binding.declaration);
        root.kind = kernel::AlgorithmSemanticScopeSubjectKind::Entity;
        root.type = entity->type.value;
        break;
    }
    case kernel::QuerySubjectKind::MechanismInstance:
    {
        const auto* instance = query.Mechanisms().Find(kernel::MechanismInstanceId{subject.id});
        if (!instance) return HandleTerminalMissing(binding, "Mechanism Query subject does not exist");
        root.kind = kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance;
        root.type = instance->type.value;
        break;
    }
    case kernel::QuerySubjectKind::StaticDefinition:
    {
        const auto* definition = catalog.FindStaticDefinition(kernel::StaticDefinitionId{subject.id});
        if (!definition) return HandleTerminalMissing(binding, "Static Definition Query subject does not exist");
        root.kind = kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition;
        root.type = definition->type.value;
        break;
    }
    case kernel::QuerySubjectKind::Relation:
    {
        const auto* relation = query.Relations().Find(kernel::RelationId{subject.id});
        if (!relation) return HandleTerminalMissing(binding, "Relation Query subject does not exist");
        if (relation->type != binding.relationType)
            return Reject(QueryEvaluationStatus::Fault, "Relation Query subject has the wrong Relation type", binding.declaration);
        root.kind = kernel::AlgorithmSemanticScopeSubjectKind::Relation;
        root.type = relation->type.value;
        break;
    }
    case kernel::QuerySubjectKind::World:
        break;
    }
    return std::nullopt;
}

// The Scope path: N subjects, N reads, one cardinality contract.
QueryEvaluationResult EvaluateScopedBinding(
    const kernel::CompiledQueryBinding& binding,
    const WorldQuerySnapshot& query,
    const kernel::FrozenRuntimeCatalog& catalog,
    const SemanticScopeSubject& root,
    AlgorithmExecutionBudget& budget,
    const std::vector<std::optional<std::vector<kernel::MechanismReference>>>& roles,
    const kernel::MechanismValue::Object* inputs
)
{
    SemanticQueryContext context{
        query,
        query.Mechanisms(),
        catalog,
        budget
    };
    if (binding.subject != kernel::QuerySubjectKind::World)
    {
        context.subject = root;
    }
    context.roles = roles;
    context.inputs = inputs;

    if (binding.expression && !binding.scopes.empty())
    {
        auto projected = EvaluateSemanticScopeProjection(binding.scopes, *binding.expression, context);
        if (projected.status == SemanticScopeStatus::BudgetExceeded)
            return Reject(QueryEvaluationStatus::BudgetExceeded, projected.message, binding.declaration);
        if (projected.status != SemanticScopeStatus::Ok && projected.status != SemanticScopeStatus::Empty)
            return Reject(QueryEvaluationStatus::Fault, projected.message, binding.declaration);
        QueryEvaluationResult output;
        output.valueKind = binding.valueKind;
        for (auto& item : projected.items)
        {
            auto& value = item.expression;
            if (value.status == SemanticExpressionStatus::Missing)
            {
                QueryEvaluationResult failure;
                if (!HandleScopedMissing(binding,
                        value.message.empty() ? "Expression Query value is missing" : value.message, failure))
                    return failure;
                continue;
            }
            if (value.status == SemanticExpressionStatus::Empty)
                return Reject(QueryEvaluationStatus::Empty, value.message, binding.declaration);
            if (value.status != SemanticExpressionStatus::Ok)
                return Reject(QueryEvaluationStatus::Fault, value.message, binding.declaration);
            output.items.push_back({std::move(item.subject), std::move(value.value)});
            ++output.visited;
        }
        return output;
    }

    if (binding.expression)
    {
        context.subject = root;
        const auto value = EvaluateSemanticExpression(*binding.expression, context);
        if (value.budgetExceeded)
            return Reject(QueryEvaluationStatus::BudgetExceeded, value.message, binding.declaration);
        if (value.status == SemanticExpressionStatus::Missing)
            return HandleTerminalMissing(binding, value.message.empty() ? "Expression Query value is missing" : value.message);
        if (value.status == SemanticExpressionStatus::Empty)
            return Reject(QueryEvaluationStatus::Empty, value.message, binding.declaration);
        if (value.status != SemanticExpressionStatus::Ok)
            return Reject(QueryEvaluationStatus::Fault, value.message, binding.declaration);
        QueryEvaluationResult output;
        output.valueKind = value.value.Kind();
        output.items.push_back({root, value.value});
        output.visited = 1;
        return output;
    }

    const SemanticScopeResult selected = EvaluateSemanticScopes(
        binding.scopes,
        binding.contextSlotCount,
        context
    );
    switch (selected.status)
    {
    case SemanticScopeStatus::Ok:
    case SemanticScopeStatus::Empty:
        break;
    case SemanticScopeStatus::BudgetExceeded:
        return Reject(
            QueryEvaluationStatus::BudgetExceeded,
            selected.message,
            binding.declaration);
    // Unavailable means a root this context cannot supply. The resolver
    // refuses those when the binding compiles, so reaching here is a Scope
    // that arrived unresolved -- a fault, and a different one from Empty.
    case SemanticScopeStatus::Unavailable:
    case SemanticScopeStatus::Fault:
        return Reject(
            QueryEvaluationStatus::Fault,
            selected.message,
            binding.declaration);
    }

    QueryEvaluationResult output;
    output.valueKind = binding.valueKind;
    for (const SemanticScopeSubject& value : selected.values)
    {
        QueryEvaluationResult failure;
        if (!ReadScopeSubject(
                binding, query, catalog, value, budget, output, failure))
        {
            return failure;
        }
    }
    return output;
}

// Whether `count` answers satisfy what the binding declared.
//
// Until now `QueryCardinality` was copied into the compiled binding and never
// read again -- a declaration with no consequence, which is the same as no
// declaration. It only became checkable once a Query could return more than
// one value.
QueryEvaluationResult ApplyCardinality(
    const kernel::CompiledQueryBinding& binding,
    QueryEvaluationResult output
)
{
    const std::size_t count = output.items.size();
    switch (binding.cardinality)
    {
    case kernel::QueryCardinality::ExactlyOne:
        if (count == 0)
        {
            return Reject(
                QueryEvaluationStatus::Empty,
                "Query Binding declares exactly one value and found none",
                binding.declaration);
        }
        if (count > 1)
        {
            return Reject(
                QueryEvaluationStatus::Fault,
                "Query Binding declares exactly one value and found "
                    + std::to_string(count),
                binding.declaration);
        }
        break;
    case kernel::QueryCardinality::ZeroOrOne:
        if (count > 1)
        {
            return Reject(
                QueryEvaluationStatus::Fault,
                "Query Binding declares at most one value and found "
                    + std::to_string(count),
                binding.declaration);
        }
        break;
    case kernel::QueryCardinality::Many:
        break;
    }
    if (count == 0)
    {
        output.status = QueryEvaluationStatus::Empty;
        output.span = binding.declaration;
    }
    return output;
}

}

QueryEvaluationResult EvaluateQueryBinding(
    const kernel::CompiledQueryBinding& binding,
    const WorldQuerySnapshot& query,
    const kernel::FrozenRuntimeCatalog& catalog,
    QuerySubject subject,
    AlgorithmExecutionBudget& budget,
    const std::vector<std::optional<std::vector<kernel::MechanismReference>>>& roles,
    const kernel::MechanismValue::Object* inputs
)
{
    if (!binding.resolved || subject.kind != binding.subject)
    {
        return Reject(
            QueryEvaluationStatus::Fault,
            "Query Binding is unresolved or received the wrong subject kind",
            binding.declaration);
    }
    if (subject.id == 0
        && binding.subject != kernel::QuerySubjectKind::World)
    {
        return HandleTerminalMissing(binding, "Query subject is absent");
    }
    SemanticScopeSubject root;
    if (binding.subjectEntityType || !binding.scopes.empty() || binding.expression
        || binding.terminal == kernel::QueryTerminalKind::ScopeValue)
    {
        if (auto failure = ResolveQueryRoot(binding, query, catalog, subject, root))
            return std::move(*failure);
    }
    if (binding.inputs.size() != (inputs ? inputs->size() : 0))
        return Reject(QueryEvaluationStatus::Fault, "Query input set differs from its declaration", binding.declaration);
    for (const auto& schema : binding.inputs)
    {
        if (!budget.Consume())
            return Reject(QueryEvaluationStatus::BudgetExceeded, "Query input validation exceeded the instruction budget", binding.declaration);
        const auto found = inputs->find(schema.name);
        if (found == inputs->end() || found->second.Kind() != schema.kind)
            return Reject(QueryEvaluationStatus::Fault, "Invalid Query input: " + schema.name, binding.declaration);
        if (schema.kind == kernel::MechanismValueKind::List && schema.listElementKind)
        {
            const auto count = std::get<kernel::MechanismValue::List>(found->second.data).size();
            if (count > std::numeric_limits<std::uint32_t>::max()
                || !budget.Consume(static_cast<std::uint32_t>(count)))
                return Reject(QueryEvaluationStatus::BudgetExceeded, "Query input validation exceeded the instruction budget", binding.declaration);
        }
        if (!kernel::MechanismValueMatchesSchema(schema, found->second))
            return Reject(QueryEvaluationStatus::Fault, "Invalid Query input: " + schema.name, binding.declaration);
    }

    if (!binding.scopes.empty() || binding.expression)
    {
        QueryEvaluationResult scoped = EvaluateScopedBinding(
            binding, query, catalog, root, budget, roles, inputs);
        if (!scoped && scoped.status != QueryEvaluationStatus::Empty)
        {
            return scoped;
        }
        scoped = ApplyCardinality(binding, std::move(scoped));
        if (!scoped && scoped.status != QueryEvaluationStatus::Empty)
        {
            return scoped;
        }
        if (!PopulateNumeric(scoped))
        {
            return Reject(
                QueryEvaluationStatus::Fault,
                "Query value is outside the fixed-point range",
                binding.declaration);
        }
        return scoped;
    }

    if (binding.terminal == kernel::QueryTerminalKind::ScopeValue)
    {
        if (binding.subject == kernel::QuerySubjectKind::World)
            return Reject(QueryEvaluationStatus::Fault, "World Query requires a Scope", binding.declaration);
        QueryEvaluationResult output;
        output.valueKind = binding.valueKind;
        output.items.push_back({root, ScopeSubjectValue(root)});
        output.visited = 1;
        return ApplyCardinality(binding, std::move(output));
    }

    QueryEvaluationResult output;
    output.valueKind = binding.valueKind;
    switch (binding.subject)
    {
    case kernel::QuerySubjectKind::Entity:
    {
        const ReadPathResult read = EvaluateSubjectReadPath(
            binding.entityPath,
            query,
            kernel::EntityId{subject.id},
            budget
        );
        if (!read)
        {
            switch (read.status)
            {
            case ReadPathStatus::TargetMissing:
                return HandleTerminalMissing(binding, read.message);
            case ReadPathStatus::Empty:
                return Reject(
                    QueryEvaluationStatus::Empty,
                    read.message,
                    binding.declaration);
            case ReadPathStatus::NotExactlyOne:
                return Reject(
                    QueryEvaluationStatus::Fault,
                    read.message,
                    binding.declaration);
            case ReadPathStatus::BudgetExceeded:
                return Reject(
                    QueryEvaluationStatus::BudgetExceeded,
                    read.message,
            binding.declaration);
            default:
                return Reject(QueryEvaluationStatus::Fault, read.message,
            binding.declaration);
            }
        }
        SemanticScopeSubject source;
        source.kind = kernel::AlgorithmSemanticScopeSubjectKind::Entity;
        source.id = subject.id;
        if (const world::EntityRecord* entity = query.Entities().Find(
                kernel::EntityId{subject.id}))
        {
            source.type = entity->type.value;
        }
        output.items.push_back({std::move(source), read.value});
        output.scaled = read.scaled;
        output.valueKind = read.kind;
        output.visited = read.visited;
        break;
    }
    case kernel::QuerySubjectKind::MechanismInstance:
    {
        const kernel::MechanismInstanceId id{subject.id};
        const kernel::MechanismInstance* instance =
            query.Mechanisms().Find(id);
        if (instance == nullptr)
        {
            return HandleTerminalMissing(
                binding, "Mechanism Query subject does not exist");
        }
        if (instance->definition != binding.mechanismDefinition)
        {
            // Both sides named. "the wrong Definition" told a reader that
            // two 64-bit numbers differed, which they could already see.
            return Reject(
                QueryEvaluationStatus::Fault,
                "Mechanism Query expects "
                    + catalog.Describe(binding.mechanismDefinition)
                    + " and was handed "
                    + catalog.Describe(instance->definition),
            binding.declaration);
        }
        const kernel::MechanismValue* value =
            query.Mechanisms().FindField(id, binding.mechanismField);
        if (value == nullptr)
        {
            return HandleTerminalMissing(
                binding, "Mechanism Query field is absent");
        }
        SemanticScopeSubject source;
        source.kind = kernel::AlgorithmSemanticScopeSubjectKind
            ::MechanismInstance;
        source.type = instance->type.value;
        source.id = subject.id;
        output.items.push_back({std::move(source), *value});
        output.visited = 1;
        break;
    }
    case kernel::QuerySubjectKind::StaticDefinition:
    {
        if (subject.id != binding.staticDefinition.value)
        {
            return Reject(
                QueryEvaluationStatus::Fault,
                "Static Definition Query expects "
                    + catalog.Describe(binding.staticDefinition)
                    + " and was handed "
                    + catalog.Describe(
                        kernel::StaticDefinitionId{subject.id}),
            binding.declaration);
        }
        const kernel::MechanismValue* value =
            catalog.FindStaticDefinitionValue(
                binding.staticDefinition,
                binding.staticDefinitionField
            );
        if (value == nullptr)
        {
            return HandleTerminalMissing(
                binding, "Static Definition Query field is absent");
        }
        SemanticScopeSubject source;
        source.kind = kernel::AlgorithmSemanticScopeSubjectKind
            ::StaticDefinition;
        source.type = binding.staticDefinitionType.value;
        source.id = subject.id;
        output.items.push_back({std::move(source), *value});
        output.visited = 1;
        break;
    }
    case kernel::QuerySubjectKind::Relation:
        return Reject(
            QueryEvaluationStatus::Fault,
            "Relation Query requires a Scope value terminal",
            binding.declaration);
    case kernel::QuerySubjectKind::World:
        return Reject(
            QueryEvaluationStatus::Fault,
            "World Query requires a Scope",
            binding.declaration);
    }
    output = ApplyCardinality(binding, std::move(output));
    if (!output && output.status != QueryEvaluationStatus::Empty)
    {
        return output;
    }
    if (!PopulateNumeric(output))
    {
        return Reject(
            QueryEvaluationStatus::Fault,
            "Query value is outside the fixed-point range",
            binding.declaration);
    }
    return output;
}

}
