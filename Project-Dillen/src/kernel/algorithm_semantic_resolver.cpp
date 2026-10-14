#include "algorithm_semantic_ir.hpp"

#include <algorithm>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <utility>

#include "frozen_runtime_catalog.hpp"

namespace dillen::kernel {

namespace {

struct ContextBinding
{
    AlgorithmContextSlotId slot;
    AlgorithmSemanticScopeSubjectKind subjectKind =
        AlgorithmSemanticScopeSubjectKind::Value;
    AlgorithmSemanticType type;
};

using ContextBindings = std::map<std::string, ContextBinding>;

bool IsNumeric(MechanismValueKind kind) noexcept
{
    return kind == MechanismValueKind::Integer
        || kind == MechanismValueKind::Decimal;
}

AlgorithmSemanticType TypeForValue(const MechanismValue& value)
{
    AlgorithmSemanticType type;
    type.valueKind = value.Kind();
    type.cardinality = AlgorithmSemanticCardinality::ExactlyOne;
    switch (type.valueKind)
    {
    case MechanismValueKind::Integer:
    case MechanismValueKind::Decimal:
        type.typeClass = AlgorithmSemanticTypeClass::Numeric;
        break;
    case MechanismValueKind::Reference:
        type.typeClass = AlgorithmSemanticTypeClass::Reference;
        if (const auto* reference =
            std::get_if<MechanismReference>(&value.data))
        {
            type.referenceKind = reference->kind;
            type.referenceType = reference->type;
        }
        break;
    case MechanismValueKind::List:
        type.typeClass = AlgorithmSemanticTypeClass::List;
        break;
    case MechanismValueKind::Object:
        type.typeClass = AlgorithmSemanticTypeClass::Object;
        break;
    default:
        type.typeClass = AlgorithmSemanticTypeClass::ExactValue;
        break;
    }
    return type;
}

AlgorithmSemanticType ReferenceType(
    MechanismReferenceKind kind,
    std::optional<std::uint64_t> typeId,
    AlgorithmSemanticCardinality cardinality
)
{
    AlgorithmSemanticType type;
    type.typeClass = AlgorithmSemanticTypeClass::Reference;
    type.valueKind = MechanismValueKind::Reference;
    type.cardinality = cardinality;
    type.referenceKind = kind;
    type.referenceType = typeId;
    return type;
}

bool IsAssignable(
    const AlgorithmSemanticType& destination,
    const AlgorithmSemanticType& source
) noexcept
{
    if (source.typeClass == AlgorithmSemanticTypeClass::Unresolved)
    {
        return true;
    }
    if (destination.valueKind == source.valueKind)
    {
        if (destination.valueKind != MechanismValueKind::Reference)
        {
            return true;
        }
        return (!destination.referenceKind || !source.referenceKind
                || destination.referenceKind == source.referenceKind)
            && (!destination.referenceType || !source.referenceType
                || destination.referenceType == source.referenceType);
    }
    return IsNumeric(destination.valueKind) && IsNumeric(source.valueKind);
}

bool IsComparisonDefined(
    const AlgorithmSemanticType& left,
    const AlgorithmSemanticType& right,
    AlgorithmCompareOperator operation
) noexcept
{
    if (left.cardinality != AlgorithmSemanticCardinality::ExactlyOne
        || right.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
    {
        return false;
    }
    if (left.typeClass == AlgorithmSemanticTypeClass::Unresolved
        || right.typeClass == AlgorithmSemanticTypeClass::Unresolved)
    {
        return true;
    }
    if (operation == AlgorithmCompareOperator::Equal
        || operation == AlgorithmCompareOperator::NotEqual)
    {
        return IsAssignable(left, right) || IsAssignable(right, left);
    }
    if (IsNumeric(left.valueKind) && IsNumeric(right.valueKind))
    {
        return true;
    }
    return left.valueKind == MechanismValueKind::String
        && right.valueKind == MechanismValueKind::String;
}

AlgorithmSemanticCardinality RoleCardinality(
    const MechanismRoleSchema& role
) noexcept
{
    if (role.maximumCount && *role.maximumCount == 1)
    {
        return role.minimumCount == 1
            ? AlgorithmSemanticCardinality::ExactlyOne
            : AlgorithmSemanticCardinality::ZeroOrOne;
    }
    return AlgorithmSemanticCardinality::Many;
}

class SemanticResolver
{
public:
    SemanticResolver(
        const CompiledMechanismLayout& invocationLayout,
        const FrozenRuntimeCatalog& catalog,
        AlgorithmSemanticBuildReport& report
    )
        : invocationLayout_(invocationLayout),
          catalog_(catalog),
          report_(report)
    {
    }

    // Query mode: no invoking Mechanism, one declared subject.
    SemanticResolver(
        const AlgorithmSemanticQuerySubject& subject,
        const FrozenRuntimeCatalog& catalog,
        AlgorithmSemanticBuildReport& report
    )
        : invocationLayout_(NoInvocation()),
          catalog_(catalog),
          report_(report),
          hasInvocation_(false),
          subject_(subject)
    {
    }

    // One Scope, standing alone. Blocks, effects and statements are an
    // Algorithm's shape; a Query Binding is a Scope and a terminal.
    bool ResolveStandaloneScope(AlgorithmSemanticScope& scope)
    {
        nextContextSlot_ = 0;
        if (!ValidateContextRoles()) return false;
        ContextBindings bindings;
        ContextBinding binding;
        return ResolveScope(scope, bindings, std::nullopt, binding);
    }

    bool ResolveStandaloneScopes(
        std::vector<AlgorithmSemanticScope>& scopes
    )
    {
        nextContextSlot_ = 0;
        if (!ValidateContextRoles()) return false;
        ContextBindings bindings;
        std::optional<ContextBinding> current;
        for (AlgorithmSemanticScope& scope : scopes)
        {
            ContextBinding binding;
            if (!ResolveScope(scope, bindings, current, binding))
            {
                return false;
            }
            current = binding;
        }
        return !scopes.empty();
    }

    std::uint32_t ContextSlotCount() const noexcept
    {
        return nextContextSlot_;
    }

    bool ResolveStandalonePredicate(AlgorithmSemanticQueryPredicate& query)
    {
        nextContextSlot_ = 0;
        if (!ValidateContextRoles()) return false;
        ContextBindings bindings;
        ContextBinding current;
        query.subject.root = AlgorithmSemanticScopeRootKind::Subject;
        query.subject.sourceSpan = query.predicate.sourceSpan;
        if (!ResolveScope(query.subject, bindings, std::nullopt, current)
            || !ResolvePredicate(query.predicate, bindings, current))
            return false;
        query.contextSlotCount = nextContextSlot_;
        query.resolved = true;
        return true;
    }

    bool ResolveStandaloneEffects(AlgorithmSemanticContextEffects& effects)
    {
        nextContextSlot_ = 0;
        if (!ValidateContextRoles()) return false;
        ContextBindings bindings;
        if (!ResolveBlock(effects.block, bindings, std::nullopt)) return false;
        effects.contextSlotCount = nextContextSlot_;
        effects.resolved = true;
        return true;
    }

    bool Resolve(AlgorithmSemanticProgram& program)
    {
        nextContextSlot_ = 0;
        for (auto& stage : program.stages)
        {
            ContextBindings bindings;
            for (AlgorithmSemanticStatement& statement : stage.second)
            {
                if (statement.kind == AlgorithmSemanticStatementKind::Control)
                {
                    continue;
                }
                if (!ResolveBlock(
                        statement.effectBlock,
                        bindings,
                        std::nullopt))
                {
                    return false;
                }
            }
        }
        program.contextSlotCount = nextContextSlot_;
        program.resolved = true;
        return true;
    }

private:
    bool ValidateContextRoles()
    {
        if (!subject_) return true;
        std::set<std::string> names;
        for (const auto& role : subject_->roles)
        {
            const auto& schema = role.schema;
            if (!IsValidMechanismSymbol(schema.name)
                || schema.name != NormalizeMechanismSymbol(schema.name)
                || !names.insert(schema.name).second
                || (schema.maximumCount
                    && schema.minimumCount > *schema.maximumCount)
                || (schema.referenceType && *schema.referenceType == 0)
                || (schema.referenceKind != MechanismReferenceKind::Entity
                    && schema.referenceKind != MechanismReferenceKind::Relation
                    && schema.referenceKind != MechanismReferenceKind::MechanismInstance
                    && schema.referenceKind != MechanismReferenceKind::StaticDefinition))
            {
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope,
                    role.sourceSpan, "invalid or duplicate explicit context role");
            }
        }
        return true;
    }

    bool Reject(
        AlgorithmSemanticBuildIssueCode code,
        AlgorithmSourceSpan span,
        std::string message
    )
    {
        report_.issues.push_back({code, span, std::move(message)});
        return false;
    }

    bool AllocateContext(AlgorithmContextSlotId& output)
    {
        if (nextContextSlot_ == std::numeric_limits<std::uint32_t>::max())
        {
            return false;
        }
        output = AlgorithmContextSlotId{nextContextSlot_++};
        return true;
    }

    const CompiledMechanismLayout* TargetMechanismLayout(
        const AlgorithmSemanticType& target
    ) const
    {
        if (!target.referenceType
            || *target.referenceType == invocationLayout_.type.value)
        {
            return &invocationLayout_;
        }
        return catalog_.FindLayout(MechanismTypeId{*target.referenceType});
    }

    bool ResolveReadPath(
        AlgorithmSemanticExpressionNode& node,
        AlgorithmSourceSpan span
    )
    {
        const AlgorithmReadPathDefinition& source = node.readPath;
        CompiledAlgorithmReadPath& output = node.compiledReadPath;
        output = {};
        output.root = source.root;
        output.constant = source.constant;
        output.reduce = source.reduce;
        output.terminal = source.terminal;
        output.traverseRelation = source.traverseRelation;
        output.relationType = source.relationType;
        output.direction = source.direction;
        output.component = source.component;

        MechanismValueKind terminalKind = MechanismValueKind::Null;
        switch (source.root)
        {
        case AlgorithmReadRoot::Constant:
            terminalKind = source.constant.Kind();
            break;
        case AlgorithmReadRoot::EventPayload:
            break;
        case AlgorithmReadRoot::SubjectEntity:
            return Reject(
                AlgorithmSemanticBuildIssueCode::InvalidExpression,
                span,
                "an Algorithm expression cannot use SubjectEntity without a "
                "Scope context"
            );
        case AlgorithmReadRoot::SelfField:
        {
            const auto field = invocationLayout_.fieldSlotsByName.find(
                source.selfField
            );
            if (field == invocationLayout_.fieldSlotsByName.end())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidExpression,
                    span,
                    "expression names an unknown invocation field"
                );
            }
            output.selfField = field->second;
            terminalKind =
                invocationLayout_.fields[field->second.value].kind;
            break;
        }
        case AlgorithmReadRoot::RoleTarget:
        {
            const auto role = invocationLayout_.roleSlotsByName.find(
                source.role
            );
            if (role == invocationLayout_.roleSlotsByName.end())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidExpression,
                    span,
                    "expression names an unknown invocation role"
                );
            }
            output.role = role->second;
            const MechanismRoleSchema& roleSchema =
                invocationLayout_.roles[role->second.value];
            if (source.terminal == AlgorithmReadTerminal::MechanismField)
            {
                if (source.traverseRelation
                    || roleSchema.referenceKind
                        != MechanismReferenceKind::MechanismInstance
                    || !roleSchema.referenceType)
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        span,
                        "Mechanism field traversal requires a typed Mechanism "
                        "Instance role"
                    );
                }
                const CompiledMechanismLayout* target = catalog_.FindLayout(
                    MechanismTypeId{*roleSchema.referenceType}
                );
                const auto field = target == nullptr
                    ? std::map<std::string, MechanismFieldSlotId>::
                        const_iterator{}
                    : target->fieldSlotsByName.find(source.targetField);
                if (target == nullptr
                    || field == target->fieldSlotsByName.end())
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        span,
                        "expression names an unknown target Mechanism field"
                    );
                }
                output.targetField = field->second;
                terminalKind = target->fields[field->second.value].kind;
                break;
            }
            if (source.terminal != AlgorithmReadTerminal::ComponentField
                || roleSchema.referenceKind
                    != MechanismReferenceKind::Entity)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidExpression,
                    span,
                    "role traversal must end at a compatible field"
                );
            }
            if (source.traverseRelation
                && catalog_.FindRelationLayout(source.relationType) == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidExpression,
                    span,
                    "expression traverses an unknown Relation type"
                );
            }
            const CompiledComponentLayout* component =
                catalog_.FindComponentLayout(source.component);
            const auto field = component == nullptr
                ? std::map<std::string, ComponentFieldSlotId>::const_iterator{}
                : component->fieldSlotsByName.find(source.componentField);
            if (component == nullptr
                || field == component->fieldSlotsByName.end())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidExpression,
                    span,
                    "expression names an unknown Component field"
                );
            }
            output.componentField = field->second;
            terminalKind = component->fields[field->second.value].kind;
            break;
        }
        }
        if (source.reduce != AlgorithmReduce::RequireOne
            && source.reduce != AlgorithmReduce::Count
            && terminalKind != MechanismValueKind::Null
            && !IsNumeric(terminalKind))
        {
            return Reject(
                AlgorithmSemanticBuildIssueCode::TypeMismatch,
                span,
                "numeric reduction requires a numeric terminal value"
            );
        }
        output.valueKind = source.reduce == AlgorithmReduce::Count
            ? MechanismValueKind::Integer
            : terminalKind;
        if (output.valueKind == MechanismValueKind::Null)
        {
            node.type = {};
            node.type.cardinality =
                AlgorithmSemanticCardinality::ExactlyOne;
        }
        else
        {
            MechanismValue sample;
            switch (output.valueKind)
            {
            case MechanismValueKind::Boolean: sample = MechanismValue(false); break;
            case MechanismValueKind::Integer: sample = MechanismValue(std::int64_t{0}); break;
            case MechanismValueKind::Decimal: sample = MechanismValue(0.0); break;
            case MechanismValueKind::String: sample = MechanismValue(""); break;
            case MechanismValueKind::Reference:
                sample = MechanismValue(MechanismReference{}); break;
            case MechanismValueKind::List:
                sample = MechanismValue(MechanismValue::List{}); break;
            case MechanismValueKind::Object:
                sample = MechanismValue(MechanismValue::Object{}); break;
            case MechanismValueKind::Null: break;
            }
            node.type = TypeForValue(sample);
        }
        node.resolved = true;
        return true;
    }

    bool ResolveExpression(
        AlgorithmSemanticExpression& expression,
        const ContextBindings& bindings,
        const std::optional<ContextBinding>& current,
        AlgorithmSourceSpan ownerSpan
    )
    {
        if (expression.root == kInvalidAlgorithmSemanticExpressionNode
            || expression.root >= expression.nodes.size())
        {
            return Reject(
                AlgorithmSemanticBuildIssueCode::InvalidExpression,
                ownerSpan,
                "expression has no valid root"
            );
        }
        std::vector<std::uint8_t> state(expression.nodes.size(), 0);
        const auto visit = [&](const auto& self,
                               AlgorithmSemanticExpressionNodeId id) -> bool
        {
            if (id >= expression.nodes.size())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidExpression,
                    ownerSpan,
                    "expression references a missing node"
                );
            }
            if (state[id] == 2) return true;
            if (state[id] == 1)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidExpression,
                    expression.nodes[id].sourceSpan,
                    "expression graph contains a cycle"
                );
            }
            state[id] = 1;
            AlgorithmSemanticExpressionNode& node = expression.nodes[id];
            switch (node.kind)
            {
            case AlgorithmSemanticExpressionKind::Constant:
                node.type = TypeForValue(node.constant);
                node.resolved = true;
                break;
            case AlgorithmSemanticExpressionKind::EventPayload:
                if (!hasInvocation_)
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        node.sourceSpan,
                        "event payload is unavailable in a Query Binding"
                    );
                }
                node.type = {};
                node.type.cardinality =
                    AlgorithmSemanticCardinality::ExactlyOne;
                node.resolved = true;
                break;
            case AlgorithmSemanticExpressionKind::ReadPath:
                if (!ResolveReadPath(node, node.sourceSpan)) return false;
                break;
            case AlgorithmSemanticExpressionKind::ScopeValue:
            {
                std::optional<ContextBinding> binding;
                if (node.contextName.empty())
                {
                    binding = current;
                }
                else
                {
                    const auto found = bindings.find(node.contextName);
                    if (found != bindings.end()) binding = found->second;
                }
                if (!binding)
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        node.sourceSpan,
                        "expression references an unknown Scope context"
                    );
                }
                node.contextSlot = binding->slot;
                node.type = binding->type;
                node.type.cardinality =
                    AlgorithmSemanticCardinality::ExactlyOne;
                node.resolved = true;
                break;
            }
            case AlgorithmSemanticExpressionKind::Field:
            {
                if (!self(self, node.target)) return false;
                const AlgorithmSemanticType& target =
                    expression.nodes[node.target].type;
                if (target.typeClass != AlgorithmSemanticTypeClass::Reference)
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::TypeMismatch,
                        node.sourceSpan,
                        "field access target is not a reference"
                    );
                }
                MechanismValueKind kind = MechanismValueKind::Null;
                const MechanismFieldSchema* fieldSchema = nullptr;
                const StaticDefinitionValueSchema* staticSchema = nullptr;
                if (node.fieldKind == AlgorithmSemanticFieldKind::Mechanism)
                {
                    if (target.referenceKind
                        && target.referenceKind
                            != MechanismReferenceKind::MechanismInstance)
                    {
                        return Reject(
                            AlgorithmSemanticBuildIssueCode::TypeMismatch,
                            node.sourceSpan,
                            "Mechanism field access requires a Mechanism "
                            "Instance context"
                        );
                    }
                    const CompiledMechanismLayout* layout =
                        TargetMechanismLayout(target);
                    const auto field = layout == nullptr
                        ? std::map<std::string, MechanismFieldSlotId>::
                            const_iterator{}
                        : layout->fieldSlotsByName.find(node.fieldName);
                    if (layout == nullptr
                        || field == layout->fieldSlotsByName.end())
                    {
                        return Reject(
                            AlgorithmSemanticBuildIssueCode::InvalidExpression,
                            node.sourceSpan,
                            "unknown Mechanism field in expression"
                        );
                    }
                    node.mechanismField = field->second;
                    fieldSchema = &layout->fields[field->second.value];
                    kind = fieldSchema->kind;
                }
                else if (node.fieldKind
                    == AlgorithmSemanticFieldKind::Component)
                {
                    if (target.referenceKind
                        && target.referenceKind
                            != MechanismReferenceKind::Entity)
                    {
                        return Reject(
                            AlgorithmSemanticBuildIssueCode::TypeMismatch,
                            node.sourceSpan,
                            "Component field access requires an Entity context"
                        );
                    }
                    const CompiledComponentLayout* layout =
                        catalog_.FindComponentLayout(node.component);
                    const auto field = layout == nullptr
                        ? std::map<std::string, ComponentFieldSlotId>::
                            const_iterator{}
                        : layout->fieldSlotsByName.find(node.fieldName);
                    if (layout == nullptr
                        || field == layout->fieldSlotsByName.end())
                    {
                        return Reject(
                            AlgorithmSemanticBuildIssueCode::InvalidExpression,
                            node.sourceSpan,
                            "unknown Component field in expression"
                        );
                    }
                    node.componentField = field->second;
                    fieldSchema = &layout->fields[field->second.value];
                    kind = fieldSchema->kind;
                }
                else
                {
                    if (target.referenceKind
                        && target.referenceKind
                            != MechanismReferenceKind::StaticDefinition)
                    {
                        return Reject(
                            AlgorithmSemanticBuildIssueCode::TypeMismatch,
                            node.sourceSpan,
                            "Static Definition field access requires a Static "
                            "Definition context"
                        );
                    }
                    StaticDefinitionTypeId definitionType;
                    if (node.staticDefinition)
                    {
                        const CompiledStaticDefinition* definition =
                            catalog_.FindStaticDefinition(node.staticDefinition);
                        if (definition == nullptr)
                        {
                            return Reject(
                                AlgorithmSemanticBuildIssueCode::InvalidExpression,
                                node.sourceSpan,
                                "unknown Static Definition in expression"
                            );
                        }
                        definitionType = definition->type;
                    }
                    else if (target.referenceType)
                    {
                        definitionType =
                            StaticDefinitionTypeId{*target.referenceType};
                    }
                    const CompiledStaticDefinitionLayout* layout =
                        catalog_.FindStaticDefinitionLayout(definitionType);
                    const auto field = layout == nullptr
                        ? std::map<std::string, StaticDefinitionFieldSlotId>::
                            const_iterator{}
                        : layout->fieldSlotsByName.find(node.fieldName);
                    if (layout == nullptr
                        || field == layout->fieldSlotsByName.end())
                    {
                        return Reject(
                            AlgorithmSemanticBuildIssueCode::InvalidExpression,
                            node.sourceSpan,
                            "unknown Static Definition field in expression"
                        );
                    }
                    node.staticDefinitionField = field->second;
                    staticSchema =
                        &layout->fields[field->second.value].value;
                    kind = staticSchema->kind;
                    node.type.typeClass = staticSchema->allowedValues.empty()
                        ? AlgorithmSemanticTypeClass::ExactValue
                        : AlgorithmSemanticTypeClass::Enumeration;
                }
                if (node.type.typeClass
                    != AlgorithmSemanticTypeClass::Enumeration)
                {
                    MechanismValue sample;
                    switch (kind)
                    {
                    case MechanismValueKind::Boolean: sample = MechanismValue(false); break;
                    case MechanismValueKind::Integer: sample = MechanismValue(std::int64_t{0}); break;
                    case MechanismValueKind::Decimal: sample = MechanismValue(0.0); break;
                    case MechanismValueKind::String: sample = MechanismValue(""); break;
                    case MechanismValueKind::Reference:
                        sample = MechanismValue(MechanismReference{}); break;
                    case MechanismValueKind::List:
                        sample = MechanismValue(MechanismValue::List{}); break;
                    case MechanismValueKind::Object:
                        sample = MechanismValue(MechanismValue::Object{}); break;
                    case MechanismValueKind::Null: break;
                    }
                    node.type = TypeForValue(sample);
                }
                node.type.valueKind = kind;
                if (kind == MechanismValueKind::Reference)
                {
                    if (fieldSchema)
                    {
                        node.type.referenceKind = fieldSchema->referenceKind;
                        node.type.referenceType = fieldSchema->referenceType;
                    }
                    else if (staticSchema)
                    {
                        node.type.referenceKind =
                            MechanismReferenceKind::StaticDefinition;
                        node.type.referenceType = staticSchema->referenceType
                            ? std::optional<std::uint64_t>(
                                staticSchema->referenceType->value)
                            : std::nullopt;
                    }
                }
                node.type.cardinality =
                    AlgorithmSemanticCardinality::ExactlyOne;
                node.resolved = true;
                break;
            }
            case AlgorithmSemanticExpressionKind::Binary:
                if (!self(self, node.left) || !self(self, node.right))
                {
                    return false;
                }
                if (!IsNumeric(expression.nodes[node.left].type.valueKind)
                    || !IsNumeric(expression.nodes[node.right].type.valueKind))
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::TypeMismatch,
                        node.sourceSpan,
                        "binary arithmetic requires numeric operands"
                    );
                }
                node.type.typeClass = AlgorithmSemanticTypeClass::Numeric;
                node.type.valueKind =
                    expression.nodes[node.left].type.valueKind
                            == MechanismValueKind::Decimal
                        || expression.nodes[node.right].type.valueKind
                            == MechanismValueKind::Decimal
                    ? MechanismValueKind::Decimal
                    : MechanismValueKind::Integer;
                node.type.cardinality =
                    AlgorithmSemanticCardinality::ExactlyOne;
                node.resolved = true;
                break;
            case AlgorithmSemanticExpressionKind::ObjectContains:
            case AlgorithmSemanticExpressionKind::ObjectSet:
            case AlgorithmSemanticExpressionKind::ObjectErase:
            case AlgorithmSemanticExpressionKind::ObjectGet:
            {
                if (!self(self, node.target) || !self(self, node.left)) return false;
                const auto& object = expression.nodes[node.target].type;
                const auto& key = expression.nodes[node.left].type;
                if (object.valueKind != MechanismValueKind::Object
                    || key.valueKind != MechanismValueKind::String
                    || object.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                    || key.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                        "Object member operations require one Object and one String key");
                const auto& keyNode = expression.nodes[node.left];
                if (keyNode.kind == AlgorithmSemanticExpressionKind::Constant
                    && std::get<std::string>(keyNode.constant.data).empty())
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression, node.sourceSpan,
                        "Object member keys cannot be empty");
                if (node.kind == AlgorithmSemanticExpressionKind::ObjectGet)
                {
                    MechanismValue sample;
                    switch (node.memberKind)
                    {
                    case MechanismValueKind::Null: break;
                    case MechanismValueKind::Boolean: sample = MechanismValue(false); break;
                    case MechanismValueKind::Integer: sample = MechanismValue(std::int64_t{0}); break;
                    case MechanismValueKind::Decimal: sample = MechanismValue(0.0); break;
                    case MechanismValueKind::String: sample = MechanismValue(""); break;
                    case MechanismValueKind::List: sample = MechanismValue(MechanismValue::List{}); break;
                    case MechanismValueKind::Object: sample = MechanismValue(MechanismValue::Object{}); break;
                    default:
                        return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                            "Object member reads require a declared non-Reference value kind");
                    }
                    node.type = TypeForValue(sample);
                    if (node.right != kInvalidAlgorithmSemanticExpressionNode)
                    {
                        if (!self(self, node.right)) return false;
                        const auto& fallback = expression.nodes[node.right].type;
                        if (fallback.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                            || fallback.valueKind != node.memberKind)
                            return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                                "Object member default must match its declared value kind");
                    }
                    node.resolved = true;
                    break;
                }
                if (node.kind == AlgorithmSemanticExpressionKind::ObjectSet)
                {
                    if (!self(self, node.right)) return false;
                    if (expression.nodes[node.right].type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                        return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                            "Object member value requires one value");
                }
                node.type.typeClass = node.kind == AlgorithmSemanticExpressionKind::ObjectContains
                    ? AlgorithmSemanticTypeClass::ExactValue : AlgorithmSemanticTypeClass::Object;
                node.type.valueKind = node.kind == AlgorithmSemanticExpressionKind::ObjectContains
                    ? MechanismValueKind::Boolean : MechanismValueKind::Object;
                node.type.cardinality = AlgorithmSemanticCardinality::ExactlyOne;
                node.resolved = true;
                break;
            }
            case AlgorithmSemanticExpressionKind::List:
            case AlgorithmSemanticExpressionKind::Object:
                if (node.kind == AlgorithmSemanticExpressionKind::Object
                    && node.objectKeys.size() != node.elements.size())
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        node.sourceSpan,
                        "Object expression keys and values differ in size"
                    );
                }
                if (node.kind == AlgorithmSemanticExpressionKind::Object)
                {
                    std::set<std::string> keys;
                    for (const std::string& key : node.objectKeys)
                    {
                        if (key.empty() || !keys.insert(key).second)
                        {
                            return Reject(
                                AlgorithmSemanticBuildIssueCode::InvalidExpression,
                                node.sourceSpan,
                                "Object expression keys must be non-empty and unique"
                            );
                        }
                    }
                }
                for (const AlgorithmSemanticExpressionNodeId element
                    : node.elements)
                {
                    if (!self(self, element)) return false;
                    if (expression.nodes[element].type.cardinality
                        != AlgorithmSemanticCardinality::ExactlyOne)
                    {
                        return Reject(
                            AlgorithmSemanticBuildIssueCode::TypeMismatch,
                            node.sourceSpan,
                            "structured values require scalar child expressions"
                        );
                    }
                }
                node.type.typeClass = node.kind
                        == AlgorithmSemanticExpressionKind::List
                    ? AlgorithmSemanticTypeClass::List
                    : AlgorithmSemanticTypeClass::Object;
                node.type.valueKind = node.kind
                        == AlgorithmSemanticExpressionKind::List
                    ? MechanismValueKind::List
                    : MechanismValueKind::Object;
                node.type.cardinality =
                    AlgorithmSemanticCardinality::ExactlyOne;
                node.resolved = true;
                break;
            }
            state[id] = 2;
            return true;
        };
        return visit(visit, expression.root);
    }

    bool ResolveScope(
        AlgorithmSemanticScope& scope,
        ContextBindings& bindings,
        const std::optional<ContextBinding>& current,
        ContextBinding& output
    )
    {
        if (!AllocateContext(scope.contextSlot))
        {
            return Reject(
                AlgorithmSemanticBuildIssueCode::InvalidScope,
                scope.sourceSpan,
                "Scope context Slot capacity exceeded"
            );
        }
        output.slot = scope.contextSlot;
        switch (scope.root)
        {
        case AlgorithmSemanticScopeRootKind::Invocation:
            if (!hasInvocation_)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "Scope root 'invocation' names the Mechanism running an "
                    "Algorithm; a Query Binding has a subject instead"
                );
            }
            output.subjectKind =
                AlgorithmSemanticScopeSubjectKind::MechanismInstance;
            output.type = ReferenceType(
                MechanismReferenceKind::MechanismInstance,
                invocationLayout_.type.value,
                AlgorithmSemanticCardinality::ExactlyOne
            );
            break;
        case AlgorithmSemanticScopeRootKind::Current:
            if (!current)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "current Scope has no parent context"
                );
            }
            scope.sourceContextSlot = current->slot;
            output = *current;
            output.slot = scope.contextSlot;
            output.type.cardinality =
                AlgorithmSemanticCardinality::ExactlyOne;
            break;
        case AlgorithmSemanticScopeRootKind::Named:
        {
            const auto found = bindings.find(scope.contextName);
            if (found == bindings.end())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "Scope references an unknown named context"
                );
            }
            scope.sourceContextSlot = found->second.slot;
            output = found->second;
            output.slot = scope.contextSlot;
            output.type.cardinality =
                AlgorithmSemanticCardinality::ExactlyOne;
            break;
        }
        case AlgorithmSemanticScopeRootKind::Role:
        {
            scope.contextRole.reset();
            if (!hasInvocation_)
            {
                const auto found = std::find_if(
                    subject_->roles.begin(), subject_->roles.end(),
                    [&scope](const auto& role) { return role.schema.name == scope.role; }
                );
                if (found == subject_->roles.end())
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope,
                        scope.sourceSpan, "Scope names an undeclared explicit context role");
                scope.roleSlot = MechanismRoleSlotId{
                    static_cast<std::uint32_t>(found - subject_->roles.begin())};
                scope.contextRole = *found;
                const auto& schema = found->schema;
                output.subjectKind = schema.referenceKind == MechanismReferenceKind::Entity
                    ? AlgorithmSemanticScopeSubjectKind::Entity
                    : schema.referenceKind == MechanismReferenceKind::Relation
                        ? AlgorithmSemanticScopeSubjectKind::Relation
                        : schema.referenceKind == MechanismReferenceKind::StaticDefinition
                            ? AlgorithmSemanticScopeSubjectKind::StaticDefinition
                            : AlgorithmSemanticScopeSubjectKind::MechanismInstance;
                output.type = ReferenceType(schema.referenceKind, schema.referenceType,
                    RoleCardinality(schema));
                break;
            }
            const auto role = invocationLayout_.roleSlotsByName.find(scope.role);
            if (role == invocationLayout_.roleSlotsByName.end())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "Scope names an unknown invocation role"
                );
            }
            scope.roleSlot = role->second;
            const MechanismRoleSchema& roleSchema =
                invocationLayout_.roles[role->second.value];
            output.subjectKind = roleSchema.referenceKind
                    == MechanismReferenceKind::Entity
                ? AlgorithmSemanticScopeSubjectKind::Entity
                : roleSchema.referenceKind
                        == MechanismReferenceKind::MechanismInstance
                    ? AlgorithmSemanticScopeSubjectKind::MechanismInstance
                    : AlgorithmSemanticScopeSubjectKind::Value;
            output.type = ReferenceType(
                roleSchema.referenceKind,
                roleSchema.referenceType,
                RoleCardinality(roleSchema)
            );
            break;
        }
        case AlgorithmSemanticScopeRootKind::EntityType:
            output.subjectKind = AlgorithmSemanticScopeSubjectKind::Entity;
            output.type = ReferenceType(
                MechanismReferenceKind::Entity,
                scope.queryType,
                AlgorithmSemanticCardinality::Many
            );
            break;
        case AlgorithmSemanticScopeRootKind::ComponentOwners:
            if (catalog_.FindComponentLayout(
                    ComponentTypeId{scope.queryType}) == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "Scope queries an unknown Component type"
                );
            }
            output.subjectKind = AlgorithmSemanticScopeSubjectKind::Entity;
            output.type = ReferenceType(
                MechanismReferenceKind::Entity,
                std::nullopt,
                AlgorithmSemanticCardinality::Many
            );
            break;
        case AlgorithmSemanticScopeRootKind::RelationType:
            if (catalog_.FindRelationLayout(
                    RelationTypeId{scope.queryType}) == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "Scope queries an unknown Relation type"
                );
            }
            output.subjectKind = AlgorithmSemanticScopeSubjectKind::Relation;
            output.type = ReferenceType(
                MechanismReferenceKind::Relation,
                scope.queryType,
                AlgorithmSemanticCardinality::Many
            );
            break;
        case AlgorithmSemanticScopeRootKind::MechanismType:
            if (catalog_.FindLayout(MechanismTypeId{scope.queryType}) == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "Scope queries an unknown Mechanism type"
                );
            }
            output.subjectKind =
                AlgorithmSemanticScopeSubjectKind::MechanismInstance;
            output.type = ReferenceType(
                MechanismReferenceKind::MechanismInstance,
                scope.queryType,
                AlgorithmSemanticCardinality::Many
            );
            break;
        case AlgorithmSemanticScopeRootKind::StaticDefinition:
        {
            const CompiledStaticDefinition* definition =
                catalog_.FindStaticDefinition(scope.staticDefinition);
            if (definition == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "Scope names an unknown Static Definition"
                );
            }
            output.subjectKind =
                AlgorithmSemanticScopeSubjectKind::StaticDefinition;
            output.type = ReferenceType(
                MechanismReferenceKind::StaticDefinition,
                definition->type.value,
                AlgorithmSemanticCardinality::ExactlyOne
            );
            break;
        }
        case AlgorithmSemanticScopeRootKind::StaticDefinitionType:
        {
            // The layout, not the definitions: a type with a compiled layout
            // and no selected definitions is an empty Scope, which is a legal
            // answer. A type with no layout at all is a Ruleset that never
            // selected this kind of Definition, and that is a mistake worth
            // rejecting at load rather than silently iterating nothing.
            if (catalog_.FindStaticDefinitionLayout(
                    scope.staticDefinitionType) == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "Scope names an unknown Static Definition type"
                );
            }
            output.subjectKind =
                AlgorithmSemanticScopeSubjectKind::StaticDefinition;
            output.type = ReferenceType(
                MechanismReferenceKind::StaticDefinition,
                scope.staticDefinitionType.value,
                AlgorithmSemanticCardinality::Many
            );
            break;
        }
        case AlgorithmSemanticScopeRootKind::Subject:
            if (!subject_)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    scope.sourceSpan,
                    "Scope root 'subject' names what a Query Binding was "
                    "asked about; an Algorithm has an invocation instead"
                );
            }
            output.subjectKind = subject_->kind;
            output.type = ReferenceType(
                subject_->referenceKind,
                subject_->referenceType,
                AlgorithmSemanticCardinality::ExactlyOne
            );
            break;
        }
        for (AlgorithmSemanticScopeStep& step : scope.steps)
        {
            if (step.kind == AlgorithmSemanticScopeStepKind::RelationEndpoint)
            {
                if (output.subjectKind
                        != AlgorithmSemanticScopeSubjectKind::Relation
                    || !output.type.referenceType)
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidScope,
                        step.sourceSpan,
                        "Relation endpoint projection requires a typed "
                        "Relation Scope"
                    );
                }
                const CompiledRelationLayout* relation =
                    catalog_.FindRelationLayout(RelationTypeId{
                        *output.type.referenceType
                    });
                if (relation == nullptr)
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidScope,
                        step.sourceSpan,
                        "Scope projects an unknown Relation type"
                    );
                }
                const std::optional<EntityTypeId>& reached =
                    step.endpoint == AlgorithmSemanticRelationEndpoint::Source
                        ? relation->sourceType
                        : relation->targetType;
                output.subjectKind =
                    AlgorithmSemanticScopeSubjectKind::Entity;
                output.type = ReferenceType(
                    MechanismReferenceKind::Entity,
                    reached
                        ? std::optional<std::uint64_t>(reached->value)
                        : std::nullopt,
                    output.type.cardinality
                );
                continue;
            }
            if (output.subjectKind
                != AlgorithmSemanticScopeSubjectKind::Entity)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    step.sourceSpan,
                    "Relation traversal requires an Entity Scope"
                );
            }
            const CompiledRelationLayout* relation =
                catalog_.FindRelationLayout(step.relationType);
            if (relation == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    step.sourceSpan,
                    "Scope traverses an unknown Relation type"
                );
            }
            const std::optional<EntityTypeId>& origin =
                step.direction == AlgorithmRelationDirection::Outgoing
                    ? relation->sourceType
                    : relation->targetType;
            if (origin && output.type.referenceType
                && origin->value != *output.type.referenceType)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidScope,
                    step.sourceSpan,
                    "Scope Entity type does not match the traversed Relation endpoint type"
                );
            }
            const std::optional<EntityTypeId>& reached =
                step.direction == AlgorithmRelationDirection::Outgoing
                    ? relation->targetType
                    : relation->sourceType;
            output.type = ReferenceType(
                MechanismReferenceKind::Entity,
                reached
                    ? std::optional<std::uint64_t>(reached->value)
                    : std::nullopt,
                AlgorithmSemanticCardinality::Many
            );
            output.subjectKind = AlgorithmSemanticScopeSubjectKind::Entity;
        }
        if (scope.requiredEntityType
            && (output.subjectKind != AlgorithmSemanticScopeSubjectKind::Entity
                || !output.type.referenceType
                || *output.type.referenceType != scope.requiredEntityType.value))
        {
            return Reject(
                AlgorithmSemanticBuildIssueCode::TypeMismatch,
                scope.sourceSpan,
                "Scope does not satisfy its required Entity type"
            );
        }
        scope.subjectKind = output.subjectKind;
        scope.type = output.type;
        if (!scope.filters.empty()
            && scope.type.cardinality
                == AlgorithmSemanticCardinality::ExactlyOne)
        {
            scope.type.cardinality =
                AlgorithmSemanticCardinality::ZeroOrOne;
            output.type.cardinality = scope.type.cardinality;
        }
        ContextBindings filterBindings = bindings;
        if (!scope.name.empty()) filterBindings[scope.name] = output;
        const std::optional<ContextBinding> filterCurrent = output;
        for (AlgorithmSemanticScopeFilter& filter : scope.filters)
        {
            if (!ResolveExpression(
                    filter.left,
                    filterBindings,
                    filterCurrent,
                    filter.sourceSpan)
                || !ResolveExpression(
                    filter.right,
                    filterBindings,
                    filterCurrent,
                    filter.sourceSpan))
            {
                return false;
            }
        }
        if (!scope.name.empty()) bindings[scope.name] = output;
        return true;
    }

    bool ResolvePredicate(
        AlgorithmSemanticPredicate& predicate,
        const ContextBindings& bindings,
        const std::optional<ContextBinding>& current
    )
    {
        switch (predicate.kind)
        {
        case AlgorithmSemanticPredicateKind::Literal:
        case AlgorithmSemanticPredicateKind::QueryCountAtLeast:
            return true;
        case AlgorithmSemanticPredicateKind::ScheduledEventTypeEquals:
        case AlgorithmSemanticPredicateKind::RngModuloEquals:
            return hasInvocation_ || Reject(
                AlgorithmSemanticBuildIssueCode::InvalidPredicate,
                predicate.sourceSpan,
                "a Query predicate cannot require an Algorithm event or RNG"
            );
        case AlgorithmSemanticPredicateKind::Compare:
            if (!ResolveExpression(
                    predicate.left,
                    bindings,
                    current,
                    predicate.sourceSpan)
                || !ResolveExpression(
                    predicate.right,
                    bindings,
                    current,
                    predicate.sourceSpan))
            {
                return false;
            }
            if (!IsComparisonDefined(
                    predicate.left.nodes[predicate.left.root].type,
                    predicate.right.nodes[predicate.right.root].type,
                    predicate.compare))
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    predicate.sourceSpan,
                    "predicate comparison is not defined for these types"
                );
            }
            return true;
        case AlgorithmSemanticPredicateKind::And:
        case AlgorithmSemanticPredicateKind::Or:
            if (predicate.children.empty())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidPredicate,
                    predicate.sourceSpan,
                    "logical predicate requires at least one child"
                );
            }
            for (AlgorithmSemanticPredicate& child : predicate.children)
            {
                if (!ResolvePredicate(child, bindings, current)) return false;
            }
            return true;
        case AlgorithmSemanticPredicateKind::Not:
            return predicate.children.size() == 1
                ? ResolvePredicate(predicate.children.front(), bindings, current)
                : Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidPredicate,
                    predicate.sourceSpan,
                    "not predicate requires exactly one child"
                );
        case AlgorithmSemanticPredicateKind::Exists:
        case AlgorithmSemanticPredicateKind::All:
        case AlgorithmSemanticPredicateKind::Count:
        {
            if (!predicate.scope)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidPredicate,
                    predicate.sourceSpan,
                    "quantified predicate requires a Scope"
                );
            }
            if (predicate.kind == AlgorithmSemanticPredicateKind::All
                && predicate.children.size() != 1)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidPredicate,
                    predicate.sourceSpan,
                    "all predicate requires exactly one child"
                );
            }
            if (predicate.children.size() > 1)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidPredicate,
                    predicate.sourceSpan,
                    "quantified predicate accepts at most one child"
                );
            }
            if (predicate.kind == AlgorithmSemanticPredicateKind::Count
                && predicate.maximumCount
                && *predicate.maximumCount < predicate.minimumCount)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidPredicate,
                    predicate.sourceSpan,
                    "count predicate maximum is below its minimum"
                );
            }
            ContextBindings nested = bindings;
            ContextBinding quantified;
            if (!ResolveScope(*predicate.scope, nested, current, quantified))
            {
                return false;
            }
            for (AlgorithmSemanticPredicate& child : predicate.children)
            {
                if (!ResolvePredicate(child, nested, quantified)) return false;
            }
            return true;
        }
        }
        return false;
    }

    bool ResolveEffect(
        AlgorithmSemanticEffect& effect,
        const ContextBindings& bindings,
        const ContextBinding& current
    )
    {
        const auto resolveContext = [&bindings, &current, this, &effect](
            const std::string& name,
            AlgorithmContextSlotId& slot,
            ContextBinding& output,
            const char* role) -> bool
        {
            if (name.empty())
            {
                output = current;
            }
            else
            {
                const auto found = bindings.find(name);
                if (found == bindings.end())
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidEffect,
                        effect.sourceSpan,
                        std::string("Effect references an unknown ") + role
                            + " context"
                    );
                }
                output = found->second;
            }
            slot = output.slot;
            return true;
        };
        ContextBinding target = current;
        if (!effect.broadcastTarget
            && !resolveContext(
                effect.targetContext,
                effect.targetContextSlot,
                target,
                "target"))
        {
            return false;
        }
        if (effect.kind == AlgorithmSemanticEffectKind::CompatibilityInstruction)
        {
            if (!hasInvocation_)
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan, "legacy bytecode Effect requires an Algorithm invocation");
            effect.resolved = true;
            return true;
        }
        if (effect.kind == AlgorithmSemanticEffectKind::SetMechanismField
            || effect.kind == AlgorithmSemanticEffectKind::AddMechanismField)
        {
            if (target.subjectKind
                != AlgorithmSemanticScopeSubjectKind::MechanismInstance)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "Mechanism field Effect requires a Mechanism Scope"
                );
            }
            const CompiledMechanismLayout* layout =
                TargetMechanismLayout(target.type);
            const auto field = layout == nullptr
                ? std::map<std::string, MechanismFieldSlotId>::const_iterator{}
                : layout->fieldSlotsByName.find(effect.fieldName);
            if (layout == nullptr || field == layout->fieldSlotsByName.end())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "Effect names an unknown Mechanism field"
                );
            }
            effect.mechanismField = field->second;
            AlgorithmSemanticType destination;
            const MechanismFieldSchema& fieldSchema =
                layout->fields[field->second.value];
            destination.valueKind = fieldSchema.kind;
            destination.referenceKind = fieldSchema.referenceKind;
            destination.referenceType = fieldSchema.referenceType;
            if (!effect.operand)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "field Effect requires an operand"
                );
            }
            if (!ResolveExpression(
                    *effect.operand,
                    bindings,
                    current,
                    effect.sourceSpan))
            {
                return false;
            }
            const AlgorithmSemanticType& source = effect.operand->nodes[
                effect.operand->root
            ].type;
            if (!IsAssignable(destination, source))
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "Effect operand is not assignable to the Mechanism field"
                );
            }
            if (effect.kind
                    == AlgorithmSemanticEffectKind::AddMechanismField
                && (!IsNumeric(destination.valueKind)
                    || !IsNumeric(source.valueKind)
                    || destination.valueKind != source.valueKind))
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "add Mechanism field Effect requires numeric values"
                );
            }
        }
        else if (effect.kind
            == AlgorithmSemanticEffectKind::SetComponentField)
        {
            if (target.subjectKind
                != AlgorithmSemanticScopeSubjectKind::Entity)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "Component field Effect requires an Entity Scope"
                );
            }
            const CompiledComponentLayout* layout =
                catalog_.FindComponentLayout(effect.component);
            const auto field = layout == nullptr
                ? std::map<std::string, ComponentFieldSlotId>::const_iterator{}
                : layout->fieldSlotsByName.find(effect.fieldName);
            if (layout == nullptr || field == layout->fieldSlotsByName.end())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "Effect names an unknown Component field"
                );
            }
            effect.componentField = field->second;
            AlgorithmSemanticType destination;
            const MechanismFieldSchema& fieldSchema =
                layout->fields[field->second.value];
            destination.valueKind = fieldSchema.kind;
            destination.referenceKind = fieldSchema.referenceKind;
            destination.referenceType = fieldSchema.referenceType;
            if (!effect.operand)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "field Effect requires an operand"
                );
            }
            if (!ResolveExpression(
                    *effect.operand,
                    bindings,
                    current,
                    effect.sourceSpan))
            {
                return false;
            }
            const AlgorithmSemanticType& source = effect.operand->nodes[
                effect.operand->root
            ].type;
            if (!IsAssignable(destination, source))
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "Effect operand is not assignable to the Component field"
                );
            }
        }
        else if (effect.kind
            == AlgorithmSemanticEffectKind::TransitionLifecycle)
        {
            if (target.subjectKind
                != AlgorithmSemanticScopeSubjectKind::MechanismInstance)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "lifecycle Effect requires a Mechanism Scope"
                );
            }
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::CreateEntity)
        {
            if (catalog_.FindEntityDefinition(effect.entityDefinition)
                == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "create Entity Effect names an unknown Definition"
                );
            }
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::AddRelation)
        {
            ContextBinding source;
            if (!resolveContext(
                    effect.sourceContext,
                    effect.sourceContextSlot,
                    source,
                    "source"))
            {
                return false;
            }
            if (source.subjectKind
                    != AlgorithmSemanticScopeSubjectKind::Entity
                || target.subjectKind
                    != AlgorithmSemanticScopeSubjectKind::Entity)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "add Relation Effect requires Entity source and target "
                    "Scopes"
                );
            }
            const CompiledRelationLayout* relation =
                catalog_.FindRelationLayout(effect.relationType);
            if (relation == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "add Relation Effect names an unknown Relation type"
                );
            }
            if ((relation->sourceType && source.type.referenceType
                    && relation->sourceType->value
                        != *source.type.referenceType)
                || (relation->targetType && target.type.referenceType
                    && relation->targetType->value
                        != *target.type.referenceType))
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "add Relation Effect endpoint types violate the Relation "
                    "schema"
                );
            }
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::RemoveRelation
            && target.subjectKind
                != AlgorithmSemanticScopeSubjectKind::Relation)
        {
            return Reject(
                AlgorithmSemanticBuildIssueCode::TypeMismatch,
                effect.sourceSpan,
                "remove Effect requires a Relation Scope"
            );
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::SpawnMechanism)
        {
            if (catalog_.FindSpawnDefinition(effect.spawn) == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "spawn Mechanism Effect names an unknown Definition"
                );
            }
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::ScheduleEvent
            || effect.kind
                == AlgorithmSemanticEffectKind::CancelEventsByType)
        {
            if (!effect.eventType
                || (effect.kind
                        == AlgorithmSemanticEffectKind::ScheduleEvent
                    && effect.dueTickOffset == 0))
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "Event Effect requires a valid type and positive delay"
                );
            }
            if (target.subjectKind
                != AlgorithmSemanticScopeSubjectKind::MechanismInstance)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "Event Effect requires a Mechanism Scope"
                );
            }
            if (effect.kind == AlgorithmSemanticEffectKind::ScheduleEvent)
            {
                if (!effect.operand)
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidEffect,
                        effect.sourceSpan,
                        "scheduled Event Effect requires a payload"
                    );
                }
                if (!ResolveExpression(
                        *effect.operand,
                        bindings,
                        current,
                        effect.sourceSpan))
                {
                    return false;
                }
                if (effect.operand->nodes[effect.operand->root].type.cardinality
                    != AlgorithmSemanticCardinality::ExactlyOne)
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::TypeMismatch,
                        effect.sourceSpan,
                        "scheduled Event payload must be a single value"
                    );
                }
            }
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::CreateRngStream
            || effect.kind
                == AlgorithmSemanticEffectKind::AdvanceRngStream)
        {
            if (!effect.rngStream
                || (effect.kind
                        == AlgorithmSemanticEffectKind::AdvanceRngStream
                    && effect.rngCount == 0))
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "RNG Effect requires a stable stream identity"
                );
            }
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::InvokeCapability)
        {
            if (effect.capabilityName.empty()
                || effect.dueTickOffset == 0
                || !effect.capabilityVersions.IsValid())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "Capability Effect has an invalid contract or delay"
                );
            }
            if (!effect.broadcastTarget
                && target.subjectKind
                    != AlgorithmSemanticScopeSubjectKind::MechanismInstance)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "targeted Capability Effect requires a Mechanism Scope"
                );
            }
            if (!effect.operand)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "Capability Effect requires a payload"
                );
            }
            if (!ResolveExpression(
                    *effect.operand,
                    bindings,
                    current,
                    effect.sourceSpan))
            {
                return false;
            }
            if (effect.operand->nodes[effect.operand->root].type.cardinality
                != AlgorithmSemanticCardinality::ExactlyOne)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::TypeMismatch,
                    effect.sourceSpan,
                    "Capability payload must be a single value"
                );
            }
            const CapabilityId capability = StableCapabilityId(
                effect.capabilityName);
            const RuntimeCapabilityContract* selected = nullptr;
            for (const PackageLockEntry& package
                : catalog_.LockedPackages().Entries())
            {
                for (const CapabilityProvision& provision
                    : package.providedCapabilities)
                {
                    if (provision.capability != capability
                        || !effect.capabilityVersions.Contains(
                            provision.version))
                    {
                        continue;
                    }
                    const RuntimeCapabilityContract* contract =
                        catalog_.FindCapability(
                            provision.capability,
                            provision.version
                        );
                    if (contract != nullptr
                        && (selected == nullptr
                            || selected->version < contract->version))
                    {
                        selected = contract;
                    }
                }
            }
            if (selected == nullptr)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    effect.sourceSpan,
                    "Capability Effect has no compatible locked contract"
                );
            }
            effect.capability = selected->id;
            effect.capabilityVersion = selected->version;
            effect.capabilityDeliveryType = CapabilityDeliveryEventType(
                selected->canonicalName);
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::DestroyMechanism
            && target.subjectKind
                != AlgorithmSemanticScopeSubjectKind::MechanismInstance)
        {
            return Reject(
                AlgorithmSemanticBuildIssueCode::TypeMismatch,
                effect.sourceSpan,
                "destroy Mechanism Effect requires a Mechanism Scope"
            );
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::DestroyEntity
            && target.subjectKind
                != AlgorithmSemanticScopeSubjectKind::Entity)
        {
            return Reject(
                AlgorithmSemanticBuildIssueCode::TypeMismatch,
                effect.sourceSpan,
                "destroy Entity Effect requires an Entity Scope"
            );
        }
        effect.resolved = true;
        return true;
    }

    bool ResolveBlock(
        AlgorithmSemanticEffectBlock& block,
        ContextBindings bindings,
        const std::optional<ContextBinding>& parent
    )
    {
        if (block.selectionStream || !block.weights.empty())
        {
            if (!block.selectionStream || block.weights.empty()
                || block.weights.size() != block.blocks.size()
                || !block.effects.empty() || !block.sequence.empty())
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                    "weighted selection requires an explicit RNG stream and one weight per branch, without effects or sequence");
            std::uint64_t total = 0;
            for (const auto weight : block.weights)
            {
                if (weight > std::numeric_limits<std::uint64_t>::max() - total)
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                        "weighted selection total overflows");
                total += weight;
            }
            if (total == 0)
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                    "weighted selection requires a positive total weight");
        }
        if (!block.sequence.empty())
        {
            std::vector<bool> seenEffects(block.effects.size(), false);
            std::vector<bool> seenBlocks(block.blocks.size(), false);
            for (const AlgorithmSemanticEffectBlock::Step& step
                : block.sequence)
            {
                std::vector<bool>& seen = step.kind
                    == AlgorithmSemanticEffectBlock::StepKind::Effect
                    ? seenEffects : seenBlocks;
                if (step.index >= seen.size() || seen[step.index])
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidEffect,
                        block.sourceSpan,
                        "Semantic Effect sequence has an invalid or duplicate step"
                    );
                }
                seen[step.index] = true;
            }
            if (std::find(seenEffects.begin(), seenEffects.end(), false)
                    != seenEffects.end()
                || std::find(seenBlocks.begin(), seenBlocks.end(), false)
                    != seenBlocks.end())
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    block.sourceSpan,
                    "Semantic Effect sequence omits an Effect or nested block"
                );
            }
        }
        ContextBinding current;
        if (!ResolveScope(block.scope, bindings, parent, current))
        {
            return false;
        }
        if (block.trigger
            && !ResolvePredicate(*block.trigger, bindings, current))
        {
            return false;
        }
        for (AlgorithmSemanticEffect& effect : block.effects)
        {
            if (!ResolveEffect(effect, bindings, current)) return false;
        }
        for (AlgorithmSemanticEffectBlock& nested : block.blocks)
        {
            if (!ResolveBlock(nested, bindings, current)) return false;
        }
        return true;
    }

    // A layout with no type, no fields and no roles, for Query mode. Bound to
    // a reference member that must always point somewhere; every root that
    // would actually read it is rejected before it can.
    static const CompiledMechanismLayout& NoInvocation()
    {
        static const CompiledMechanismLayout empty{};
        return empty;
    }

    const CompiledMechanismLayout& invocationLayout_;
    const FrozenRuntimeCatalog& catalog_;
    AlgorithmSemanticBuildReport& report_;
    bool hasInvocation_ = true;
    std::optional<AlgorithmSemanticQuerySubject> subject_;
    std::uint32_t nextContextSlot_ = 0;
};

}

bool ResolveAlgorithmSemanticProgram(
    const AlgorithmSemanticProgram& source,
    const CompiledMechanismLayout& invocationLayout,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticProgram& output,
    AlgorithmSemanticBuildReport& report
)
{
    output = source;
    report = {};
    output.resolved = false;
    if (!SemanticResolver(invocationLayout, catalog, report).Resolve(output))
    {
        output = {};
        return false;
    }
    return true;
}

bool ResolveQuerySemanticScope(
    const AlgorithmSemanticScope& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticScope& output,
    std::uint32_t& contextSlotCount,
    AlgorithmSemanticBuildReport& report
)
{
    output = source;
    report = {};
    contextSlotCount = 0;
    SemanticResolver resolver(subject, catalog, report);
    if (!resolver.ResolveStandaloneScope(output))
    {
        output = {};
        return false;
    }
    contextSlotCount = resolver.ContextSlotCount();
    return true;
}

bool ResolveQuerySemanticPredicate(
    const AlgorithmSemanticPredicate& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticQueryPredicate& output,
    AlgorithmSemanticBuildReport& report
)
{
    output = {};
    report = {};
    output.predicate = source;
    if (!catalog.IsFrozen())
    {
        report.issues.push_back({
            AlgorithmSemanticBuildIssueCode::InvalidSourceProgram,
            source.sourceSpan, "Query predicate requires a frozen Catalog"
        });
        output = {};
        return false;
    }
    const bool validSubject =
        (subject.kind == AlgorithmSemanticScopeSubjectKind::Entity
            && subject.referenceKind == MechanismReferenceKind::Entity)
        || (subject.kind == AlgorithmSemanticScopeSubjectKind::Relation
            && subject.referenceKind == MechanismReferenceKind::Relation)
        || (subject.kind == AlgorithmSemanticScopeSubjectKind::MechanismInstance
            && subject.referenceKind == MechanismReferenceKind::MechanismInstance)
        || (subject.kind == AlgorithmSemanticScopeSubjectKind::StaticDefinition
            && subject.referenceKind == MechanismReferenceKind::StaticDefinition);
    if (!validSubject || (subject.referenceType && *subject.referenceType == 0))
    {
        report.issues.push_back({
            AlgorithmSemanticBuildIssueCode::InvalidScope, source.sourceSpan,
            "Query predicate subject requires a consistent reference kind and type"
        });
        output = {};
        return false;
    }
    if (!SemanticResolver(subject, catalog, report)
            .ResolveStandalonePredicate(output))
    {
        output = {};
        return false;
    }
    return true;
}

bool ResolveQuerySemanticScopes(
    const std::vector<AlgorithmSemanticScope>& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    std::vector<AlgorithmSemanticScope>& output,
    std::uint32_t& contextSlotCount,
    AlgorithmSemanticBuildReport& report
)
{
    output = source;
    report = {};
    contextSlotCount = 0;
    SemanticResolver resolver(subject, catalog, report);
    if (!resolver.ResolveStandaloneScopes(output))
    {
        output.clear();
        return false;
    }
    contextSlotCount = resolver.ContextSlotCount();
    return true;
}

bool ResolveContextSemanticTransaction(
    const AlgorithmSemanticPredicate& precondition,
    const AlgorithmSemanticEffectBlock& effects,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticContextTransaction& output,
    AlgorithmSemanticBuildReport& report
)
{
    output = {};
    AlgorithmSemanticContextTransaction resolved;
    if (!ResolveQuerySemanticPredicate(precondition, subject, catalog, resolved.precondition, report)
        || !ResolveContextSemanticEffects(effects, subject, catalog, resolved.effects, report))
        return false;
    resolved.catalogFingerprint = catalog.Fingerprint();
    resolved.resolved = true;
    output = std::move(resolved);
    return true;
}

bool ResolveContextSemanticEffects(
    const AlgorithmSemanticEffectBlock& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticContextEffects& output,
    AlgorithmSemanticBuildReport& report
)
{
    output = {};
    AlgorithmSemanticPredicate subjectCheck;
    subjectCheck.kind = AlgorithmSemanticPredicateKind::Literal;
    subjectCheck.sourceSpan = source.sourceSpan;
    AlgorithmSemanticQueryPredicate resolvedCheck;
    if (!ResolveQuerySemanticPredicate(subjectCheck, subject, catalog,
            resolvedCheck, report)) return false;
    output.subject = subject;
    output.block = source;
    if (!SemanticResolver(subject, catalog, report).ResolveStandaloneEffects(output))
    {
        output = {};
        return false;
    }
    return true;
}

}
