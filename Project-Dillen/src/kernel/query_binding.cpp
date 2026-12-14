#include "query_binding.hpp"

#include <algorithm>

#include "runtime_compiler.hpp"

namespace dillen::kernel {

namespace {

AlgorithmSemanticScopeSubjectKind ToScopeSubjectKind(
    QuerySubjectKind subject
) noexcept
{
    switch (subject)
    {
    case QuerySubjectKind::Entity:
        return AlgorithmSemanticScopeSubjectKind::Entity;
    case QuerySubjectKind::MechanismInstance:
        return AlgorithmSemanticScopeSubjectKind::MechanismInstance;
    case QuerySubjectKind::StaticDefinition:
        return AlgorithmSemanticScopeSubjectKind::StaticDefinition;
    case QuerySubjectKind::Relation:
        return AlgorithmSemanticScopeSubjectKind::Relation;
    case QuerySubjectKind::World:
        return AlgorithmSemanticScopeSubjectKind::Value;
    }
    return AlgorithmSemanticScopeSubjectKind::Entity;
}

MechanismReferenceKind ToReferenceKind(QuerySubjectKind subject) noexcept
{
    switch (subject)
    {
    case QuerySubjectKind::Entity:
        return MechanismReferenceKind::Entity;
    case QuerySubjectKind::MechanismInstance:
        return MechanismReferenceKind::MechanismInstance;
    case QuerySubjectKind::StaticDefinition:
        return MechanismReferenceKind::StaticDefinition;
    case QuerySubjectKind::Relation:
        return MechanismReferenceKind::Relation;
    case QuerySubjectKind::World:
        return MechanismReferenceKind::Custom;
    }
    return MechanismReferenceKind::Entity;
}

}

bool CompileQueryBinding(
    const QueryBindingDefinition& definition,
    const FrozenRuntimeCatalog& catalog,
    CompiledQueryBinding& output,
    std::string& message
)
{
    output = {};
    message.clear();
    if (!catalog.IsFrozen())
    {
        message = "a Query Binding can only compile against a frozen Catalog";
        return false;
    }
    output.subject = definition.subject;
    output.declaration = definition.declaration;
    output.subjectEntityType = definition.subjectEntityType;
    if (definition.subjectEntityType && (definition.subject != QuerySubjectKind::Entity
        || !*definition.subjectEntityType
        || std::none_of(catalog.EntityDefinitions().begin(), catalog.EntityDefinitions().end(),
            [&](const auto& entity) { return entity.type == *definition.subjectEntityType; })))
    {
        message = "Query subject_type requires a known Entity type and subject=entity";
        return false;
    }
    output.cardinality = definition.cardinality;
    output.terminal = definition.terminal;
    output.missing = definition.missing;
    output.mechanismDefinition = definition.mechanismDefinition;
    output.mechanismType = definition.mechanismType;
    output.mechanismVersion = definition.mechanismVersion;
    output.staticDefinition = definition.staticDefinition;
    output.staticDefinitionType = definition.staticDefinitionType;
    output.relationType = definition.relationType;
    output.roles = definition.roles;
    output.inputs = definition.inputs;
    output.scopeResult = ToScopeSubjectKind(definition.subject);
    if ((!definition.roles.empty() || !definition.inputs.empty())
        && definition.scopes.empty() && !definition.expression)
    {
        message = "Query context declarations require a Scope or expression";
        return false;
    }

    if (definition.expression && definition.terminal != QueryTerminalKind::Expression)
    {
        message = "Expression Query requires result=expression";
        return false;
    }
    if (!definition.scopes.empty() || definition.expression)
    {
        AlgorithmSemanticQuerySubject root;
        root.roles = definition.roles;
        root.inputs = definition.inputs;
        root.kind = output.scopeResult;
        root.referenceKind = ToReferenceKind(definition.subject);
        if (definition.subjectEntityType)
            root.referenceType = definition.subjectEntityType->value;
        else if (definition.subject == QuerySubjectKind::MechanismInstance)
        {
            const CompiledMechanismDefinition* compiled =
                catalog.FindDefinition(definition.mechanismDefinition);
            if (compiled == nullptr)
            {
                message = "Query Binding names an unknown Mechanism "
                          "Definition";
                return false;
            }
            root.referenceType = compiled->type.value;
        }
        else if (definition.subject == QuerySubjectKind::StaticDefinition)
        {
            const CompiledStaticDefinition* compiled =
                catalog.FindStaticDefinition(definition.staticDefinition);
            if (compiled == nullptr)
            {
                message = "Query Binding names an unknown Static Definition";
                return false;
            }
            root.referenceType = compiled->type.value;
        }
        else if (definition.subject == QuerySubjectKind::Relation)
        {
            if (!definition.relationType
                || catalog.FindRelationLayout(definition.relationType)
                    == nullptr)
            {
                message = "Query Binding names an unknown Relation type";
                return false;
            }
            root.referenceType = definition.relationType.value;
        }

        if (definition.expression)
        {
            AlgorithmSemanticBuildReport report;
            output.expression.emplace();
            if (!ResolveQuerySemanticProjection(definition.scopes, *definition.expression,
                    root, catalog, output.scopes, *output.expression, report))
            {
                message = report.issues.empty() ? "Query expression did not resolve" : report.issues.front().message;
                return false;
            }
            output.valueKind = output.expression->expression.nodes[output.expression->expression.root].type.valueKind;
            output.contextSlotCount = output.expression->contextSlotCount;
            if (!output.scopes.empty()) output.scopeResult = output.scopes.back().subjectKind;
            output.resolved = true;
            return true;
        }
        std::vector<AlgorithmSemanticScope> resolved;
        AlgorithmSemanticBuildReport report;
        if (!ResolveQuerySemanticScopes(
                definition.scopes,
                root,
                catalog,
                resolved,
                output.contextSlotCount,
                report))
        {
            message = report.issues.empty()
                ? "the Query Binding's Scope did not resolve"
                : report.issues.front().message;
            return false;
        }
        output.scopeResult = resolved.back().subjectKind;
        output.scopes = std::move(resolved);
    }

    QueryTerminalKind inferred = QueryTerminalKind::Automatic;
    switch (output.scopeResult)
    {
    case AlgorithmSemanticScopeSubjectKind::Entity:
        inferred = QueryTerminalKind::EntityField;
        break;
    case AlgorithmSemanticScopeSubjectKind::MechanismInstance:
        inferred = QueryTerminalKind::MechanismField;
        break;
    case AlgorithmSemanticScopeSubjectKind::StaticDefinition:
        inferred = QueryTerminalKind::StaticDefinitionField;
        break;
    case AlgorithmSemanticScopeSubjectKind::Relation:
    case AlgorithmSemanticScopeSubjectKind::Value:
        inferred = QueryTerminalKind::ScopeValue;
        break;
    default:
        break;
    }
    if (output.terminal == QueryTerminalKind::Automatic)
    {
        output.terminal = inferred;
    }
    else if (output.terminal != inferred
        && output.terminal != QueryTerminalKind::ScopeValue
        && output.terminal != QueryTerminalKind::GraphDistance)
    {
        message = "a Query Binding's declared terminal does not match its Scope result";
        return false;
    }

    switch (output.terminal)
    {
    case QueryTerminalKind::EntityField:
        if (definition.componentVersion == 0
            || !LowerSubjectReadPath(
                definition.entityPath,
                catalog,
                definition.componentVersion,
                message,
                output.entityPath))
        {
            if (message.empty())
            {
                message = "an Entity Query Binding needs a Component version";
            }
            return false;
        }
        output.valueKind = output.entityPath.valueKind;
        break;
    case QueryTerminalKind::MechanismField:
    {
        const CompiledMechanismDefinition* compiled = definition.mechanismDefinition
            ? catalog.FindDefinition(definition.mechanismDefinition)
            : nullptr;
        if (definition.mechanismDefinition && compiled == nullptr)
        {
            message = "Mechanism Query Binding names an unknown Definition";
            return false;
        }
        const MechanismTypeId type = definition.mechanismType
            ? definition.mechanismType
            : compiled == nullptr ? MechanismTypeId{} : compiled->type;
        const std::uint32_t version = definition.mechanismVersion != 0
            ? definition.mechanismVersion
            : compiled == nullptr ? 0 : compiled->schemaVersion;
        if (!type || version == 0
            || (compiled != nullptr
                && (compiled->type != type
                    || compiled->schemaVersion != version)))
        {
            message = "Mechanism Query Binding needs one Mechanism type and schema version";
            return false;
        }
        if (!output.scopes.empty()
            && output.scopes.back().type.referenceType
            && *output.scopes.back().type.referenceType != type.value)
        {
            message = "Mechanism Query Binding terminal type differs from its Scope result";
            return false;
        }
        const CompiledMechanismLayout* layout = catalog.FindLayout(type, version);
        const auto slot = layout == nullptr
            ? std::map<std::string, MechanismFieldSlotId>::const_iterator{}
            : layout->fieldSlotsByName.find(definition.field);
        if (layout == nullptr || slot == layout->fieldSlotsByName.end())
        {
            message = "Mechanism Query Binding names an unknown layout field";
            return false;
        }
        output.mechanismDefinition = definition.mechanismDefinition;
        output.mechanismType = type;
        output.mechanismVersion = version;
        output.mechanismField = slot->second;
        output.valueKind = layout->fields[slot->second.value].kind;
        break;
    }
    case QueryTerminalKind::StaticDefinitionField:
    {
        const CompiledStaticDefinition* compiled = definition.staticDefinition
            ? catalog.FindStaticDefinition(definition.staticDefinition)
            : nullptr;
        if (definition.staticDefinition && compiled == nullptr)
        {
            message = "Static Definition Query Binding names an unknown Definition";
            return false;
        }
        const StaticDefinitionTypeId type = definition.staticDefinitionType
            ? definition.staticDefinitionType
            : compiled == nullptr ? StaticDefinitionTypeId{} : compiled->type;
        if (!type || (compiled != nullptr && compiled->type != type))
        {
            message = "Static Definition Query Binding needs one Definition type";
            return false;
        }
        if (!output.scopes.empty()
            && output.scopes.back().type.referenceType
            && *output.scopes.back().type.referenceType != type.value)
        {
            message = "Static Definition Query Binding terminal type differs from its Scope result";
            return false;
        }
        const CompiledStaticDefinitionLayout* layout =
            catalog.FindStaticDefinitionLayout(type);
        const auto slot = layout == nullptr
            ? std::map<std::string, StaticDefinitionFieldSlotId>::const_iterator{}
            : layout->fieldSlotsByName.find(definition.field);
        if (layout == nullptr || slot == layout->fieldSlotsByName.end())
        {
            message = "Static Definition Query Binding field layout is unavailable";
            return false;
        }
        output.staticDefinition = definition.staticDefinition;
        output.staticDefinitionType = type;
        output.staticDefinitionField = slot->second;
        output.valueKind = layout->fields[slot->second.value].value.kind;
        break;
    }
    case QueryTerminalKind::GraphDistance:
        if (output.scopes.empty() || !output.scopes.back().graphDistanceAvailable)
        {
            message = "graph_distance Query requires a Graph result without further traversal";
            return false;
        }
        output.valueKind = MechanismValueKind::Decimal;
        break;
    case QueryTerminalKind::ScopeValue:
        if (output.scopes.empty()
            && output.subject == QuerySubjectKind::World)
        {
            message = "a World Scope value Query Binding needs a Scope";
            return false;
        }
        output.valueKind = output.scopeResult
                == AlgorithmSemanticScopeSubjectKind::Value
            ? output.scopes.back().type.valueKind
            : MechanismValueKind::Reference;
        break;
    case QueryTerminalKind::Automatic:
    case QueryTerminalKind::Expression:
        message = "Query Binding terminal was not resolved";
        return false;
    }
    output.resolved = true;
    return true;
}

}
