#include "algorithm_semantic_ir.hpp"

#include <algorithm>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#include "frozen_runtime_catalog.hpp"

namespace dillen::kernel {

class AlgorithmSemanticResolutionCache
{
public:
    using BindingSignature = std::tuple<
        AlgorithmSemanticScopeSubjectKind, AlgorithmSemanticTypeClass,
        MechanismValueKind, AlgorithmSemanticCardinality,
        std::optional<MechanismReferenceKind>, std::optional<std::uint64_t>, bool>;
    using StaticArguments = std::map<std::uint32_t, std::string>;
    // Target, captured contexts, static arguments, and the caller names the
    // body may bind again (they decide what each nested call is charged).
    using TemplateSignature = std::tuple<BindingSignature,
        std::vector<std::pair<std::string, BindingSignature>>, StaticArguments,
        std::set<std::string>>;
    using FieldSignature = std::tuple<std::string, MechanismValueKind,
        std::optional<MechanismValueKind>, std::optional<MechanismReferenceKind>,
        std::optional<std::uint64_t>>;
    using RoleSignature = std::tuple<std::string, MechanismReferenceKind,
        std::optional<std::uint64_t>, std::size_t, std::optional<std::size_t>>;
    using SpanSignature = std::tuple<std::uint32_t, std::size_t, std::uint32_t, std::uint32_t,
        std::uint32_t, std::size_t, std::uint32_t, std::uint32_t>;
    using ContextRoleSignature = std::tuple<RoleSignature, AlgorithmSemanticRoleMissingPolicy, SpanSignature>;
    using SubjectSignature = std::tuple<AlgorithmSemanticScopeSubjectKind,
        MechanismReferenceKind, std::optional<std::uint64_t>>;

    struct Environment
    {
        bool hasInvocation = false;
        bool stagedReads = false;
        std::uint64_t fingerprintHigh = 0;
        std::uint64_t fingerprintLow = 0;
        std::uint64_t layoutType = 0;
        std::uint32_t layoutVersion = 0;
        std::vector<FieldSignature> fields;
        std::vector<RoleSignature> roles;
        std::map<std::string, MechanismFieldSlotId> fieldSlots;
        std::map<std::string, MechanismRoleSlotId> roleSlots;
        std::optional<SubjectSignature> subject;
        std::vector<ContextRoleSignature> contextRoles;

        bool operator<(const Environment& other) const
        {
            return std::tie(hasInvocation, stagedReads, fingerprintHigh, fingerprintLow,
                layoutType, layoutVersion, fields, roles, fieldSlots, roleSlots, subject, contextRoles)
                < std::tie(other.hasInvocation, other.stagedReads, other.fingerprintHigh, other.fingerprintLow,
                    other.layoutType, other.layoutVersion, other.fields, other.roles,
                    other.fieldSlots, other.roleSlots, other.subject, other.contextRoles);
        }
    };

    struct Resolved
    {
        std::shared_ptr<const AlgorithmSemanticResolvedTemplate> program;
        std::size_t depth = 0;
    };

    struct Definition
    {
        std::shared_ptr<const AlgorithmSemanticEffectTemplate> source;
        std::map<TemplateSignature, Resolved> variants;
        std::optional<std::set<std::uint32_t>> staticParameters;
        std::size_t definitionDepth = 0;
        // Every context name the body or a template it calls may look up,
        // and every name it may bind. Over-approximations; set together with
        // staticParameters.
        std::set<std::string> referencedNames;
        std::set<std::string> localNames;
    };

    using Definitions = std::map<const AlgorithmSemanticEffectTemplate*, Definition>;
    std::map<const FrozenRuntimeCatalog*, std::map<Environment, Definitions>> catalogs;
};

std::shared_ptr<AlgorithmSemanticResolutionCache> CreateAlgorithmSemanticResolutionCache()
{
    return std::make_shared<AlgorithmSemanticResolutionCache>();
}

namespace {

struct ContextBinding
{
    AlgorithmContextSlotId slot;
    AlgorithmSemanticScopeSubjectKind subjectKind =
        AlgorithmSemanticScopeSubjectKind::Value;
    AlgorithmSemanticType type;
    bool graphDistanceAvailable = false;
};

using ContextBindings = std::map<std::string, ContextBinding>;

using BindingSignature = AlgorithmSemanticResolutionCache::BindingSignature;
using TemplateSignature = AlgorithmSemanticResolutionCache::TemplateSignature;

BindingSignature Signature(const ContextBinding& binding)
{
    return {binding.subjectKind, binding.type.typeClass, binding.type.valueKind,
        binding.type.cardinality, binding.type.referenceKind,
        binding.type.referenceType, binding.graphDistanceAvailable};
}

// Context names a template body can look up in its lexical frames, and names
// it can bind into them. Over-approximate both: a name looked up that is
// missing here would leave the body unable to see a caller context, and a
// bound name missing here would miscount what a nested call is charged.
struct TemplateNameUse
{
    std::set<std::string> referenced;
    std::set<std::string> local;
};

void CollectTemplateNames(const AlgorithmSemanticScope& scope, TemplateNameUse& use);
void CollectTemplateNames(const AlgorithmSemanticPredicate& predicate, TemplateNameUse& use);

void CollectTemplateNames(const AlgorithmSemanticExpression& expression, TemplateNameUse& use)
{
    for (const auto& node : expression.nodes)
    {
        if (!node.contextName.empty()) use.referenced.insert(node.contextName);
        if (node.aggregate)
        {
            CollectTemplateNames(node.aggregate->scope, use);
            CollectTemplateNames(node.aggregate->value, use);
        }
    }
}

void CollectTemplateNames(const AlgorithmSemanticScope& scope, TemplateNameUse& use)
{
    if (!scope.contextName.empty()) use.referenced.insert(scope.contextName);
    if (!scope.name.empty()) use.local.insert(scope.name);
    if (!scope.graphFrom.empty()) use.local.insert(scope.graphFrom);
    for (const auto* expression : {&scope.collection, &scope.graphStart, &scope.graphGoal, &scope.graphCost})
        if (*expression) CollectTemplateNames(**expression, use);
    for (const auto& neighbor : scope.graphNeighbors) CollectTemplateNames(neighbor, use);
    for (const auto& filter : scope.filters)
    {
        CollectTemplateNames(filter.left, use);
        CollectTemplateNames(filter.right, use);
    }
    for (const auto& predicate : scope.predicates) CollectTemplateNames(predicate, use);
}

void CollectTemplateNames(const AlgorithmSemanticPredicate& predicate, TemplateNameUse& use)
{
    for (const auto& child : predicate.children) CollectTemplateNames(child, use);
    if (predicate.scope) CollectTemplateNames(*predicate.scope, use);
    CollectTemplateNames(predicate.left, use);
    CollectTemplateNames(predicate.right, use);
}

void CollectTemplateNames(const AlgorithmSemanticEffect& effect, TemplateNameUse& use)
{
    if (!effect.targetContext.empty()) use.referenced.insert(effect.targetContext);
    if (!effect.sourceContext.empty()) use.referenced.insert(effect.sourceContext);
    if (!effect.resultContext.empty()) use.local.insert(effect.resultContext);
    if (effect.operand) CollectTemplateNames(*effect.operand, use);
    for (const auto& role : effect.invocationRoles) CollectTemplateNames(role.second, use);
}

bool IsTemplateParameterType(MechanismValueKind kind)
{
    return kind == MechanismValueKind::Integer || kind == MechanismValueKind::Decimal
        || kind == MechanismValueKind::String
        || kind == MechanismValueKind::Boolean;
}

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
        AlgorithmSemanticBuildReport& report,
        AlgorithmSemanticResolutionCache* cache = nullptr
    )
        : invocationLayout_(invocationLayout),
          catalog_(catalog),
          report_(report),
          cache_(cache ? *cache : localCache_)
    {
    }

    // Query mode: no invoking Mechanism, one declared subject.
    SemanticResolver(
        const AlgorithmSemanticQuerySubject& subject,
        const FrozenRuntimeCatalog& catalog,
        AlgorithmSemanticBuildReport& report,
        AlgorithmSemanticResolutionCache* cache = nullptr
    )
        : invocationLayout_(NoInvocation()),
          catalog_(catalog),
          report_(report),
          hasInvocation_(false),
          subject_(subject),
          cache_(cache ? *cache : localCache_)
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

    bool ResolveStandaloneExpression(AlgorithmSemanticQueryExpression& query)
    {
        nextContextSlot_ = 0;
        if (!ValidateContextRoles()) return false;
        ContextBindings bindings;
        ContextBinding current;
        query.subject.root = AlgorithmSemanticScopeRootKind::Subject;
        query.subject.name = "subject";
        if (query.expression.root < query.expression.nodes.size())
            query.subject.sourceSpan = query.expression.nodes[query.expression.root].sourceSpan;
        if (!ResolveScope(query.subject, bindings, std::nullopt, current)
            || !ResolveExpression(query.expression, bindings, current, query.subject.sourceSpan)) return false;
        query.contextSlotCount = nextContextSlot_;
        query.resolved = true;
        return true;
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
        stagedReads_ = program.readOwnWrites;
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
        if (!node.readPath)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression, span,
                "ReadPath source is missing");
        const AlgorithmReadPathDefinition& source = *node.readPath;
        auto compiled = std::make_shared<CompiledAlgorithmReadPath>();
        node.compiledReadPath = compiled;
        CompiledAlgorithmReadPath& output = *compiled;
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
        if (expressionDepth_ >= 64)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression, ownerSpan, "Nested expression exceeds depth limit");
        struct DepthGuard { std::size_t& depth; ~DepthGuard() { --depth; } } guard{expressionDepth_};
        ++expressionDepth_;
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
            case AlgorithmSemanticExpressionKind::TemplateParameter:
                if (!templateParameterTypes_
                    || node.templateParameter >= templateParameterTypes_->size())
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        node.sourceSpan, "template parameter is unavailable or out of range");
                node.type = {};
                node.type.valueKind = (*templateParameterTypes_)[node.templateParameter];
                node.type.typeClass = IsNumeric(node.type.valueKind)
                    ? AlgorithmSemanticTypeClass::Numeric : AlgorithmSemanticTypeClass::ExactValue;
                if (templateStaticArguments_)
                {
                    const auto found = templateStaticArguments_->find(node.templateParameter);
                    if (found != templateStaticArguments_->end())
                    {
                        node.kind = AlgorithmSemanticExpressionKind::Constant;
                        node.constant = MechanismValue(found->second);
                    }
                }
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
            case AlgorithmSemanticExpressionKind::Calendar:
            case AlgorithmSemanticExpressionKind::CalendarDate:
            {
                const bool reading = node.kind == AlgorithmSemanticExpressionKind::Calendar;
                if (node.elements.size() != (reading ? 6 : 4)
                    || (reading && node.calendarPart != "year" && node.calendarPart != "month"
                        && node.calendarPart != "day" && node.calendarPart != "unit" && node.calendarPart != "units"
                        && node.calendarPart != "days_in_month"))
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression, node.sourceSpan, "invalid calendar expression shape or part");
                for (std::size_t index = 0; index < node.elements.size(); ++index)
                {
                    if (!self(self, node.elements[index])) return false;
                    const auto& type = expression.nodes[node.elements[index]].type;
                    const auto expected = index == 2 ? MechanismValueKind::List
                        : index == 3 ? (reading ? MechanismValueKind::Boolean : MechanismValueKind::String) : MechanismValueKind::Integer;
                    if (type.valueKind != expected || type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                        return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan, "calendar operand has the wrong type or cardinality");
                }
                node.type = TypeForValue(MechanismValue(std::int64_t{0}));
                node.resolved = true;
                break;
            }
            case AlgorithmSemanticExpressionKind::ReadPath:
                if (!ResolveReadPath(node, node.sourceSpan)) return false;
                break;
            case AlgorithmSemanticExpressionKind::ScopeValue:
            case AlgorithmSemanticExpressionKind::GraphDistance:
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
                if (node.kind == AlgorithmSemanticExpressionKind::GraphDistance)
                {
                    if (!binding->graphDistanceAvailable)
                        return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression, node.sourceSpan,
                            "graph_distance requires a Graph result context without further traversal");
                    node.type = TypeForValue(MechanismValue(0.0));
                }
                node.type.cardinality =
                    AlgorithmSemanticCardinality::ExactlyOne;
                node.resolved = true;
                break;
            }
            case AlgorithmSemanticExpressionKind::ContextCondition:
            {
                if (node.contextNamespace.empty() || node.contextNamespace.find("::") != std::string::npos
                    || node.contextPredicate.find("::") != std::string::npos
                    || node.objectKeys.size() != node.elements.size())
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression, node.sourceSpan,
                        "context_condition requires an explicit namespace, an unqualified predicate name and named roles");
                if (!self(self, node.left) || !self(self, node.target)) return false;
                const auto& identity = expression.nodes[node.left].type;
                const auto& subject = expression.nodes[node.target].type;
                if (identity.valueKind != MechanismValueKind::String
                    || identity.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                    || subject.typeClass != AlgorithmSemanticTypeClass::Reference
                    || subject.referenceKind != MechanismReferenceKind::Entity
                    || !subject.referenceType || *subject.referenceType == 0
                    || subject.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                        "context_condition requires one String identity and one typed Entity subject");
                std::set<std::string> names;
                for (std::size_t index = 0; index < node.elements.size(); ++index)
                {
                    if (node.objectKeys[index].empty() || !names.insert(node.objectKeys[index]).second)
                        return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression, node.sourceSpan,
                            "context_condition role names must be distinct and nonempty");
                    if (!self(self, node.elements[index])) return false;
                    const auto& role = expression.nodes[node.elements[index]].type;
                    if (role.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                        || (role.valueKind != MechanismValueKind::List
                            && (role.typeClass != AlgorithmSemanticTypeClass::Reference
                                || role.referenceKind != MechanismReferenceKind::Entity
                                || !role.referenceType || *role.referenceType == 0)))
                        return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                            "context_condition roles require typed Entity references or Lists of Entity references");
                }
                node.type = TypeForValue(MechanismValue(false));
                node.resolved = true;
                break;
            }
            case AlgorithmSemanticExpressionKind::DefinitionFields:
            {
                if (!self(self, node.target)) return false;
                const auto& target = expression.nodes[node.target].type;
                if (target.typeClass != AlgorithmSemanticTypeClass::Reference
                    || target.referenceKind != MechanismReferenceKind::StaticDefinition
                    || !target.referenceType || *target.referenceType == 0
                    || target.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch,
                        node.sourceSpan, "definition_fields requires one typed Static Definition reference");
                if (!catalog_.FindStaticDefinitionLayout(StaticDefinitionTypeId{*target.referenceType}))
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        node.sourceSpan, "definition_fields target type is not in the frozen Catalog");
                if (node.definitionNumeric != AlgorithmSemanticDefinitionNumeric::Preserve
                    && node.definitionNumeric != AlgorithmSemanticDefinitionNumeric::Decimal)
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        node.sourceSpan, "definition_fields has an invalid numeric mode");
                if (node.left != kInvalidAlgorithmSemanticExpressionNode)
                {
                    if (!self(self, node.left)) return false;
                    const auto& key = expression.nodes[node.left].type;
                    if (key.valueKind != MechanismValueKind::String
                        || key.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                        return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch,
                            node.sourceSpan, "definition_fields key requires one String");
                }
                node.type = TypeForValue(MechanismValue(MechanismValue::Object{}));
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
                            "unknown Static Definition field in expression: " + node.fieldName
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
            case AlgorithmSemanticExpressionKind::FifoPartitionFold:
            case AlgorithmSemanticExpressionKind::DecimalMember:
            case AlgorithmSemanticExpressionKind::IntegerQuotient:
            {
                if (!self(self, node.left) || !self(self, node.right)) return false;
                const bool walk = node.kind == AlgorithmSemanticExpressionKind::FifoPartitionFold;
                const bool quotient = node.kind == AlgorithmSemanticExpressionKind::IntegerQuotient;
                const auto& first = expression.nodes[node.left].type;
                const auto& second = expression.nodes[node.right].type;
                if (first.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                    || second.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                    || first.valueKind != (walk ? MechanismValueKind::List : quotient ? MechanismValueKind::Integer : MechanismValueKind::Object)
                    || second.valueKind != (walk ? MechanismValueKind::Object : quotient ? MechanismValueKind::Integer : MechanismValueKind::String))
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                        "Value operation has incompatible operand types");
                node.type = walk ? TypeForValue(MechanismValue(MechanismValue::Object{}))
                                 : quotient ? TypeForValue(MechanismValue(std::int64_t{0})) : TypeForValue(MechanismValue(0.0));
                node.resolved = true;
                break;
            }
            case AlgorithmSemanticExpressionKind::IntegerRange:
                if (!self(self, node.left) || !self(self, node.right)) return false;
                if (expression.nodes[node.left].type.valueKind != MechanismValueKind::Integer
                    || expression.nodes[node.right].type.valueKind != MechanismValueKind::Integer
                    || expression.nodes[node.left].type.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                    || expression.nodes[node.right].type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                        "Integer range requires single Integer begin and exclusive end");
                node.type = TypeForValue(MechanismValue(MechanismValue::List{}));
                node.resolved = true;
                break;
            case AlgorithmSemanticExpressionKind::ListAppend:
                if (!self(self, node.left) || !self(self, node.right)) return false;
                if (expression.nodes[node.left].type.valueKind != MechanismValueKind::List
                    || expression.nodes[node.left].type.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                    || expression.nodes[node.right].type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                        "List append requires one List and one value");
                node.type = TypeForValue(MechanismValue(MechanismValue::List{}));
                node.resolved = true;
                break;
            case AlgorithmSemanticExpressionKind::Aggregate:
            {
                if (!node.aggregate)
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression, node.sourceSpan, "Aggregate has no scope");
                node.aggregate = std::make_shared<AlgorithmSemanticAggregate>(*node.aggregate);
                auto& aggregate = *node.aggregate;
                auto nested = bindings;
                ContextBinding selected;
                if (!ResolveScope(aggregate.scope, nested, current, selected)) return false;
                if (aggregate.reducer == AlgorithmReduce::Count)
                    node.type = TypeForValue(MechanismValue(std::int64_t{0}));
                else
                {
                    if (!ResolveExpression(aggregate.value, nested, selected, node.sourceSpan)) return false;
                    node.type = aggregate.value.nodes[aggregate.value.root].type;
                    if (node.type.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                        || (aggregate.reducer != AlgorithmReduce::RequireOne
                            && aggregate.reducer != AlgorithmReduce::Collect && !IsNumeric(node.type.valueKind)))
                        return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan, "Aggregate requires single numeric values, or require_one");
                    if (aggregate.reducer != AlgorithmReduce::Sum && aggregate.reducer != AlgorithmReduce::Minimum
                        && aggregate.reducer != AlgorithmReduce::Maximum && aggregate.reducer != AlgorithmReduce::RequireOne
                        && aggregate.reducer != AlgorithmReduce::Collect)
                        return Reject(AlgorithmSemanticBuildIssueCode::InvalidExpression, node.sourceSpan, "Unknown aggregate reducer");
                    if (aggregate.reducer == AlgorithmReduce::Collect)
                        node.type = TypeForValue(MechanismValue(MechanismValue::List{}));
                }
                node.resolved = true;
                break;
            }
            case AlgorithmSemanticExpressionKind::Floor:
                if (!self(self, node.left)) return false;
                if (!IsNumeric(expression.nodes[node.left].type.valueKind)
                    || expression.nodes[node.left].type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan, "Floor requires one numeric value");
                node.type = TypeForValue(MechanismValue(std::int64_t{0}));
                node.resolved = true;
                break;
            case AlgorithmSemanticExpressionKind::SquareRoot:
                if (!self(self, node.left)) return false;
                if ((expression.nodes[node.left].type.valueKind != MechanismValueKind::Integer
                        && expression.nodes[node.left].type.valueKind != MechanismValueKind::Decimal)
                    || expression.nodes[node.left].type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                        "Square root requires one numeric value");
                node.type = TypeForValue(MechanismValue(0.0));
                node.resolved = true;
                break;
            case AlgorithmSemanticExpressionKind::ObjectFilter:
            {
                if (!self(self, node.target) || !self(self, node.left)) return false;
                const auto& object = expression.nodes[node.target].type;
                const auto& value = expression.nodes[node.left].type;
                if (node.fieldName.empty() || object.valueKind != MechanismValueKind::Object
                    || object.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                    || value.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan, "Object filter requires one Object, one value and a member field");
                node.type = object;
                node.resolved = true;
                break;
            }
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
                    case MechanismValueKind::Reference:
                        if (!node.memberReferenceKind || !node.memberReferenceType || *node.memberReferenceType == 0)
                            return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                                "Object Reference reads require a declared reference kind and type");
                        sample = MechanismValue(MechanismReference{*node.memberReferenceKind, *node.memberReferenceType, 1});
                        break;
                    default:
                        return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                            "Object member reads require a supported declared value kind");
                    }
                    node.type = TypeForValue(sample);
                    if (node.right != kInvalidAlgorithmSemanticExpressionNode)
                    {
                        if (!self(self, node.right)) return false;
                        const auto& fallback = expression.nodes[node.right].type;
                        if (fallback.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                            || fallback.valueKind != node.memberKind
                            || fallback.referenceKind != node.type.referenceKind
                            || fallback.referenceType != node.type.referenceType)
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
        ContextBinding& output,
        std::size_t graphDepth = 0
    )
    {
        if (graphDepth > 64)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan, "Graph Scope nesting exceeds the supported depth");
        if (!AllocateContext(scope.contextSlot))
        {
            return Reject(
                AlgorithmSemanticBuildIssueCode::InvalidScope,
                scope.sourceSpan,
                "Scope context Slot capacity exceeded"
            );
        }
        output.slot = scope.contextSlot;
        output.graphDistanceAvailable = false;
        if (scope.root != AlgorithmSemanticScopeRootKind::Graph
            && scope.graphOrder != AlgorithmSemanticGraphOrder::Default)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan,
                "Graph ordering requires a Graph Scope");
        switch (scope.root)
        {
        case AlgorithmSemanticScopeRootKind::Graph:
        {
            if (scope.graphOrder != AlgorithmSemanticGraphOrder::Default
                && scope.graphOrder != AlgorithmSemanticGraphOrder::DistanceAscending
                && scope.graphOrder != AlgorithmSemanticGraphOrder::DistanceDescending)
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan,
                    "Unknown Graph ordering");
            if (!scope.graphStart || scope.graphNeighbors.size() != 1 || scope.graphNodeLimit == 0
                || scope.graphFrom.empty() || !scope.steps.empty()
                || (scope.graphGoal && (!scope.filters.empty() || !scope.predicates.empty())))
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan,
                    "Graph requires start, one neighbor Scope, a positive node limit and a from binding; goal paths cannot be postfiltered");
            if (!ResolveExpression(*scope.graphStart, bindings, current, scope.sourceSpan)) return false;
            const auto startType = scope.graphStart->nodes[scope.graphStart->root].type;
            if (startType.referenceKind != MechanismReferenceKind::Entity || !startType.referenceType
                || startType.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan,
                    "Graph start must be one typed Entity reference");
            if (scope.graphGoal)
            {
                if (!ResolveExpression(*scope.graphGoal, bindings, current, scope.sourceSpan)) return false;
                const auto goalType = scope.graphGoal->nodes[scope.graphGoal->root].type;
                if (goalType.referenceKind != startType.referenceKind || goalType.referenceType != startType.referenceType
                    || goalType.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan,
                        "Graph goal and start must have the same Entity type");
            }
            if (!AllocateContext(scope.graphFromSlot))
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan, "Graph context capacity exceeded");
            ContextBinding origin;
            origin.slot = scope.graphFromSlot;
            origin.subjectKind = AlgorithmSemanticScopeSubjectKind::Entity;
            origin.type = startType;
            auto nested = bindings;
            nested[scope.graphFrom] = origin;
            auto& neighbors = scope.graphNeighbors.front();
            if (neighbors.name == scope.graphFrom)
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan, "Graph neighbor binding shadows from");
            ContextBinding candidate;
            if (!ResolveScope(neighbors, nested, origin, candidate, graphDepth + 1)) return false;
            if (candidate.subjectKind != origin.subjectKind || candidate.type.referenceType != startType.referenceType)
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan,
                    "Graph neighbors must preserve the start Entity type");
            if (scope.graphCost)
            {
                candidate.type.cardinality = AlgorithmSemanticCardinality::ExactlyOne;
                if (!neighbors.name.empty()) nested[neighbors.name] = candidate;
                if (!ResolveExpression(*scope.graphCost, nested, candidate, scope.sourceSpan)) return false;
                const auto costType = scope.graphCost->nodes[scope.graphCost->root].type;
                if (!IsNumeric(costType.valueKind) || costType.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan,
                        "Graph edge cost must be one numeric value");
            }
            output.subjectKind = origin.subjectKind;
            output.type = startType;
            output.type.cardinality = AlgorithmSemanticCardinality::Many;
            output.graphDistanceAvailable = true;
            break;
        }
        case AlgorithmSemanticScopeRootKind::Collection:
            if (!scope.collection || !ResolveExpression(*scope.collection, bindings, current, scope.sourceSpan)) return false;
            if (const auto& type = scope.collection->nodes[scope.collection->root].type;
                (type.valueKind != MechanismValueKind::List && type.valueKind != MechanismValueKind::Object)
                || type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, scope.sourceSpan,
                    "Collection Scope requires one List or Object");
            output.subjectKind = AlgorithmSemanticScopeSubjectKind::Value;
            output.type = TypeForValue(MechanismValue(MechanismValue::Object{}));
            output.type.cardinality = AlgorithmSemanticCardinality::Many;
            break;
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
            output.graphDistanceAvailable = false;
            if (step.kind == AlgorithmSemanticScopeStepKind::RelationEndpoint)
            {
                if (!step.additionalRelations.empty() || step.bidirectional)
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, step.sourceSpan,
                        "Relation endpoint projection cannot declare alternative traversals");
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
            if (step.bidirectional && (!relation->sourceType || relation->sourceType != relation->targetType))
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, step.sourceSpan,
                    "Bidirectional traversal requires identical typed Relation endpoints");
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
            for (const auto alternateType : step.additionalRelations)
            {
                const auto* alternate = catalog_.FindRelationLayout(alternateType);
                if (!alternate || alternate->sourceType != relation->sourceType
                    || alternate->targetType != relation->targetType)
                    return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, step.sourceSpan,
                        "Relation alternatives must exist and have identical endpoint types");
            }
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
        scope.graphDistanceAvailable = output.graphDistanceAvailable;
        if ((!scope.filters.empty() || !scope.predicates.empty())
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
        for (auto& predicate : scope.predicates)
        {
            if (!ResolvePredicate(predicate, filterBindings, filterCurrent, graphDepth + 1)) return false;
        }
        if (!scope.name.empty()) bindings[scope.name] = output;
        return true;
    }

    bool ResolvePredicate(
        AlgorithmSemanticPredicate& predicate,
        const ContextBindings& bindings,
        const std::optional<ContextBinding>& current,
        std::size_t depth = 0
    )
    {
        if (depth > 64)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidPredicate, predicate.sourceSpan, "Predicate nesting exceeds the supported depth");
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
                if (!ResolvePredicate(child, bindings, current, depth + 1)) return false;
            }
            return true;
        case AlgorithmSemanticPredicateKind::Not:
            return predicate.children.size() == 1
                ? ResolvePredicate(predicate.children.front(), bindings, current, depth + 1)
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
            if (!ResolveScope(*predicate.scope, nested, current, quantified, depth + 1))
            {
                return false;
            }
            for (AlgorithmSemanticPredicate& child : predicate.children)
            {
                if (!ResolvePredicate(child, nested, quantified, depth + 1)) return false;
            }
            return true;
        }
        }
        return false;
    }

    bool ResolveEffect(
        AlgorithmSemanticEffect& effect,
        ContextBindings& bindings,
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
        else if (effect.kind == AlgorithmSemanticEffectKind::SampleInteger)
        {
            if (!effect.rngStream || !effect.operand || effect.resultContext.empty()
                || HasLocalBinding(bindings, effect.resultContext))
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, effect.sourceSpan,
                    "integer sampling requires a stream, upper bound and unique bind name");
            if (!ResolveExpression(*effect.operand, bindings, current, effect.sourceSpan)) return false;
            const auto& type = effect.operand->nodes[effect.operand->root].type;
            if (type.valueKind != MechanismValueKind::Integer || type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, effect.sourceSpan,
                    "integer sampling upper bound must be one Integer");
            if (!AllocateContext(effect.resultContextSlot)) return false;
            ContextBinding result;
            result.slot = effect.resultContextSlot;
            result.type = TypeForValue(MechanismValue(std::int64_t{0}));
            bindings.insert_or_assign(effect.resultContext, result);
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::InstantiateEntity)
        {
            const auto* definition = catalog_.FindEntityDefinition(effect.entityDefinition);
            if (!definition || !effect.operand || effect.resultContext.empty()
                || HasLocalBinding(bindings, effect.resultContext) || (hasInvocation_ && !stagedReads_))
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, effect.sourceSpan,
                    "instantiate Entity requires a known Definition, ordinal, unique bind name and staged world reads");
            if (!ResolveExpression(*effect.operand, bindings, current, effect.sourceSpan)) return false;
            const auto& type = effect.operand->nodes[effect.operand->root].type;
            if (type.valueKind != MechanismValueKind::Integer || type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, effect.sourceSpan,
                    "instantiate Entity ordinal must be one Integer");
            if (!AllocateContext(effect.resultContextSlot)) return false;
            ContextBinding result;
            result.slot = effect.resultContextSlot;
            result.subjectKind = AlgorithmSemanticScopeSubjectKind::Entity;
            result.type = ReferenceType(MechanismReferenceKind::Entity, definition->type.value,
                AlgorithmSemanticCardinality::ExactlyOne);
            bindings.insert_or_assign(effect.resultContext, result);
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::AddRelation
            || (effect.kind == AlgorithmSemanticEffectKind::RemoveRelation && effect.relationType))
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
        else if (effect.kind == AlgorithmSemanticEffectKind::InvokeContext)
        {
            if (effect.contextNamespace.empty() || effect.contextNamespace.find("::") != std::string::npos
                || effect.invocationEntry.find("::") != std::string::npos || !effect.operand
                || !ResolveExpression(*effect.operand, bindings, current, effect.sourceSpan))
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, effect.sourceSpan,
                    "Context invocation requires an explicit namespace and unqualified entry");
            const auto& identity = effect.operand->nodes[effect.operand->root];
            if (identity.type.valueKind != MechanismValueKind::String
                || identity.type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, effect.sourceSpan,
                    "Context invocation identity requires one String");
            for (auto& role : effect.invocationRoles)
            {
                if (role.first.empty() || !ResolveExpression(role.second, bindings, current, effect.sourceSpan)) return false;
                const auto& type = role.second.nodes[role.second.root].type;
                if (type.cardinality != AlgorithmSemanticCardinality::ExactlyOne
                    || (type.valueKind != MechanismValueKind::List
                        && (type.typeClass != AlgorithmSemanticTypeClass::Reference || !type.referenceType)))
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, effect.sourceSpan,
                        "Context invocation roles require typed references or Lists of references");
            }
        }
        else if (effect.kind == AlgorithmSemanticEffectKind::CallContext)
        {
            if (!subject_ || effect.contextNamespace.empty() || !effect.operand
                || !ResolveExpression(*effect.operand, bindings, current, effect.sourceSpan))
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, effect.sourceSpan,
                    "context call requires an explicit namespace and identity in a context program");
            const auto& identity = effect.operand->nodes[effect.operand->root];
            const auto* name = std::get_if<std::string>(&identity.constant.data);
            if (identity.kind != AlgorithmSemanticExpressionKind::Constant || !name || name->empty())
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, effect.sourceSpan,
                    "context call identity must be a nonempty constant string");
            effect.contextProgram = StableContextProgramId(effect.contextNamespace + "::" + *name);
            const auto* program = catalog_.FindContextProgram(effect.contextProgram);
            if (!program || program->entries.empty())
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, effect.sourceSpan,
                    "context call target is not in the frozen ruleset: " + effect.contextNamespace + "::" + *name);
            const auto& expected = program->entries.front().transaction.effects.subject;
            if (target.subjectKind != expected.kind
                || (expected.referenceType && target.type.referenceType != expected.referenceType))
                return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, effect.sourceSpan,
                    "context call subject does not match the target program");
            effect.callRoleSlots.assign(expected.roles.size(), {});
            for (const auto& mapping : effect.callRoles)
            {
                const auto destination = std::find_if(expected.roles.begin(), expected.roles.end(),
                    [&](const auto& role) { return role.schema.name == mapping.first; });
                const auto source = std::find_if(subject_->roles.begin(), subject_->roles.end(),
                    [&](const auto& role) { return role.schema.name == mapping.second; });
                const bool conditionalSubject = mapping.second == "@subject_if_type_matches";
                const bool fromSubject = mapping.second == "@subject" || conditionalSubject;
                if (destination != expected.roles.end() && (fromSubject || mapping.second == "@target"))
                {
                    const auto referenceKind = fromSubject ? std::optional<MechanismReferenceKind>(subject_->referenceKind) : target.type.referenceKind;
                    const auto referenceType = fromSubject ? subject_->referenceType : target.type.referenceType;
                    if ((fromSubject && subject_->kind == AlgorithmSemanticScopeSubjectKind::Value)
                        || referenceKind != destination->schema.referenceKind
                        || (destination->schema.referenceType && referenceType != destination->schema.referenceType))
                    {
                        if (conditionalSubject) continue;
                        return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, effect.sourceSpan, "context call role context type does not match");
                    }
                    auto& role = effect.callRoleSlots[static_cast<std::size_t>(destination - expected.roles.begin())];
                    role.source = fromSubject ? AlgorithmSemanticEffect::CallRole::Source::Subject : AlgorithmSemanticEffect::CallRole::Source::Target;
                    continue;
                }
                if (destination == expected.roles.end() || source == subject_->roles.end()
                    || destination->schema.referenceKind != source->schema.referenceKind
                    || destination->schema.referenceType != source->schema.referenceType)
                    return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, effect.sourceSpan,
                        "context call role mapping is unknown or has incompatible types");
                effect.callRoleSlots[static_cast<std::size_t>(destination - expected.roles.begin())]
                    = {AlgorithmSemanticEffect::CallRole::Source::Role, MechanismRoleSlotId{static_cast<std::uint32_t>(source - subject_->roles.begin())}};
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

    bool HasLocalBinding(const ContextBindings& bindings, const std::string& name) const
    {
        const auto found = bindings.find(name);
        return found != bindings.end()
            && (found->second.slot.value == 0
                || found->second.slot.value > templateCaptureCount_);
    }

    AlgorithmSemanticResolutionCache::Definitions& TemplateDefinitions()
    {
        if (!templateDefinitions_)
        {
            AlgorithmSemanticResolutionCache::Environment environment;
            environment.hasInvocation = hasInvocation_;
            environment.stagedReads = stagedReads_;
            environment.fingerprintHigh = catalog_.Fingerprint().high;
            environment.fingerprintLow = catalog_.Fingerprint().low;
            environment.layoutType = invocationLayout_.type.value;
            environment.layoutVersion = invocationLayout_.schemaVersion;
            environment.fieldSlots = invocationLayout_.fieldSlotsByName;
            environment.roleSlots = invocationLayout_.roleSlotsByName;
            for (const auto& field : invocationLayout_.fields)
                environment.fields.emplace_back(field.name, field.kind, field.listElementKind,
                    field.referenceKind, field.referenceType);
            const auto roleSignature = [](const MechanismRoleSchema& role) {
                return AlgorithmSemanticResolutionCache::RoleSignature{role.name, role.referenceKind,
                    role.referenceType, role.minimumCount, role.maximumCount};
            };
            for (const auto& role : invocationLayout_.roles)
                environment.roles.push_back(roleSignature(role));
            if (subject_)
            {
                environment.subject = AlgorithmSemanticResolutionCache::SubjectSignature{
                    subject_->kind, subject_->referenceKind, subject_->referenceType};
                for (const auto& role : subject_->roles)
                {
                    const auto& span = role.sourceSpan;
                    environment.contextRoles.emplace_back(roleSignature(role.schema), role.missing,
                        AlgorithmSemanticResolutionCache::SpanSignature{
                            span.begin.source, span.begin.offset, span.begin.line, span.begin.column,
                            span.end.source, span.end.offset, span.end.line, span.end.column});
                }
            }
            templateDefinitions_ = &cache_.catalogs[&catalog_][std::move(environment)];
        }
        return *templateDefinitions_;
    }

    bool AnalyzeStaticTemplateParameters(
        const std::shared_ptr<const AlgorithmSemanticEffectTemplate>& definition,
        AlgorithmSourceSpan callSpan,
        std::vector<const AlgorithmSemanticEffectTemplate*>& active
    )
    {
        if (!definition)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, callSpan,
                "template call requires a definition");
        std::size_t activeDepth = 0;
        for (const auto* parent : active) activeDepth += parent->CallDepthCost();
        if (activeDepth + definition->CallDepthCost() > 32
            || std::find(active.begin(), active.end(), definition.get()) != active.end())
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, callSpan,
                "template call contains a cycle or exceeds depth limit (32)");
        auto& cached = TemplateDefinitions()[definition.get()];
        cached.source = definition;
        if (cached.staticParameters)
        {
            if (activeDepth + cached.definitionDepth > 32)
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, callSpan,
                    "template call exceeds depth limit (32)");
            return true;
        }
        active.push_back(definition.get());
        struct AnalysisGuard
        {
            std::vector<const AlgorithmSemanticEffectTemplate*>& active;
            ~AnalysisGuard() { active.pop_back(); }
        } guard{active};
        std::set<std::uint32_t> required;
        std::size_t depth = definition->CallDepthCost();
        const auto requireParameter = [&](const AlgorithmSemanticExpressionNode& node) {
            if (node.templateParameter >= definition->parameterTypes.size()
                || definition->parameterTypes[node.templateParameter] != MechanismValueKind::String)
                return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, node.sourceSpan,
                    "template context-call identity parameter must have String type");
            required.insert(node.templateParameter);
            return true;
        };
        TemplateNameUse names;     
        const auto visit = [&](const AlgorithmSemanticEffectBlock& root) -> bool
        {
        std::vector<const AlgorithmSemanticEffectBlock*> pending{&root};
        while (!pending.empty())
        {
        const auto* current = pending.back();
        pending.pop_back();
        CollectTemplateNames(current->scope, names);
        if (current->trigger)
            CollectTemplateNames(*current->trigger, names);

        for (const auto& effect : current->effects)
            CollectTemplateNames(effect, names);

        for (const auto& effect : current->effects)
        {
            if (effect.kind
                    != AlgorithmSemanticEffectKind::CallContext
                || !effect.operand
                || effect.operand->root
                    >= effect.operand->nodes.size())
            {
                continue;
            }
            const auto& identity =
                effect.operand->nodes[effect.operand->root];

            if (identity.kind
                    == AlgorithmSemanticExpressionKind::TemplateParameter
                && !requireParameter(identity))
            {
                return false;
            }
        }
        if (current->templateCall)
        {
            const auto& call = *current->templateCall;

            if (!AnalyzeStaticTemplateParameters(
                    call.definition,
                    current->sourceSpan,
                    active))
            {
                return false;
            }
            const auto& nested =
                TemplateDefinitions().at(call.definition.get());

            depth = std::max(
                depth,
                nested.definitionDepth
                    + definition->CallDepthCost()
            );
            if (!call.targetContext.empty())
                names.referenced.insert(call.targetContext);

            for (const auto& argument : call.arguments)
                CollectTemplateNames(argument, names);

            names.referenced.insert(
                nested.referencedNames.begin(),
                nested.referencedNames.end()
            );

            names.local.insert(
                nested.localNames.begin(),
                nested.localNames.end()
            );
            for (const auto parameter : *nested.staticParameters)
            {
                if (parameter >= call.arguments.size()
                    || call.arguments[parameter].root
                        >= call.arguments[parameter].nodes.size())
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        current->sourceSpan,
                        "template context-call identity argument is missing"
                    );
                }
                const auto& argument =
                    call.arguments[parameter];

                const auto& rootNode =
                    argument.nodes[argument.root];

                if (rootNode.kind
                        == AlgorithmSemanticExpressionKind::TemplateParameter
                    && !requireParameter(rootNode))
                {
                    return false;
                }
            }
        }
        for (auto it = current->blocks.rbegin();
             it != current->blocks.rend(); ++it)
            {
            pending.push_back(&*it);
            }
        }

            return true;
        };
        if (!visit(definition->body))return false;
        cached.referencedNames = std::move(names.referenced);
        cached.localNames = std::move(names.local);
        cached.staticParameters = std::move(required);
        cached.definitionDepth = depth;
        return true;
    }

    bool ResolveTemplateCall(
        AlgorithmSemanticEffectBlock& block,
        const ContextBindings& bindings,
        const ContextBinding& current
    )
    {
        block.templateCall = std::make_shared<AlgorithmSemanticTemplateCall>(*block.templateCall);
        auto& call = *block.templateCall;
        call.program.reset();
        call.captures.clear();
        if (!call.definition || call.definition->identity.empty())
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                "template call requires an identified definition");
        if (call.definition->runtimeHeader)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                "template call comes from a frozen Runtime Catalog; resolve from its authored IR");
        const auto& definition = *call.definition;
        if (definition.contextProgramBody && !definition.parameterTypes.empty())
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                "shared context body requires a zero-parameter template");
        std::size_t activeDepth = 0;
        for (const auto& active : activeTemplates_) activeDepth += active.first->CallDepthCost();
        if (activeDepth + definition.CallDepthCost() > 32
            || std::any_of(activeTemplates_.begin(), activeTemplates_.end(),
                [&definition](const auto& active) { return active.first == &definition; }))
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                "template call contains a cycle or exceeds depth limit (32)");
        if (call.arguments.size() != definition.parameterTypes.size())
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                "template argument count does not match its parameters");
        for (std::size_t index = 0; index < call.arguments.size(); ++index)
        {
            const auto expected = definition.parameterTypes[index];
            if (!IsTemplateParameterType(expected))
                return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, block.sourceSpan,
                    "template parameters require Integer, Decimal, String or Boolean types");
            auto& argument = call.arguments[index];
            if (!ResolveExpression(argument, bindings, current, block.sourceSpan)) return false;
            const auto& type = argument.nodes[argument.root].type;
            if (type.typeClass == AlgorithmSemanticTypeClass::Unresolved
                || type.valueKind != expected
                || type.cardinality != AlgorithmSemanticCardinality::ExactlyOne)
                return Reject(AlgorithmSemanticBuildIssueCode::TypeMismatch, block.sourceSpan,
                    "template argument must exactly match its parameter type and cardinality");
        }
        std::vector<const AlgorithmSemanticEffectTemplate*> analysisStack;
        if (!AnalyzeStaticTemplateParameters(call.definition, block.sourceSpan, analysisStack))
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                "while analyzing template call '" + definition.identity + "'");
        auto& cachedDefinition = TemplateDefinitions().at(&definition);
        if (activeDepth + cachedDefinition.definitionDepth > 32)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                "template call exceeds depth limit (32)");
        AlgorithmSemanticResolutionCache::StaticArguments staticArguments;
        for (const auto parameter : *cachedDefinition.staticParameters)
        {
            const auto& argument = call.arguments[parameter];
            const auto& root = argument.nodes[argument.root];
            const auto* value = std::get_if<std::string>(&root.constant.data);
            if (root.kind != AlgorithmSemanticExpressionKind::Constant || !value || value->empty())
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                    "template context-call identity argument must be a nonempty constant string");
            staticArguments.emplace(parameter, *value);
        }
        ContextBinding target = current;
        if (!call.targetContext.empty() && call.targetContext != "current")
        {
            const auto found = bindings.find(call.targetContext);
            if (found == bindings.end())
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, block.sourceSpan,
                    "template target names an unknown caller context");
            target = found->second;
        }
        call.targetContextSlot = target.slot;
        target.slot = AlgorithmContextSlotId{0};
        target.type.cardinality = AlgorithmSemanticCardinality::ExactlyOne;
        TemplateSignature signature{Signature(target), {}, staticArguments, {}};
        ContextBindings captured;
        if (bindings.size() >= std::numeric_limits<std::uint32_t>::max() - 1)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidScope, block.sourceSpan,
                "template captures exceed context slot capacity");
        // A caller's local contexts are the ones it bound rather than
        // captured. Those an enclosing call already counted are in
        // templateColliding_; the others are new at this call site. The body
        // may bind any of either kind again, which the variant must record.
        auto& colliding = std::get<3>(signature);
        if (templateColliding_)
            for (const auto& name : *templateColliding_)
                if (cachedDefinition.localNames.count(name) != 0) colliding.insert(name);
        std::uint32_t legacyLocalCount = 0;
        for (const auto& [name, binding] : bindings)
        {
            if (binding.slot.value == 0 || binding.slot.value > templateCaptureCount_)
            {
                if (!templateColliding_ || templateColliding_->count(name) == 0) ++legacyLocalCount;
                if (cachedDefinition.localNames.count(name) != 0) colliding.insert(name);
            }
            if (cachedDefinition.referencedNames.count(name) == 0) continue;
            std::get<1>(signature).emplace_back(name, Signature(binding));
            call.captures.push_back(binding.slot);
            auto local = binding;
            local.slot = AlgorithmContextSlotId{static_cast<std::uint32_t>(call.captures.size())};
            captured.emplace(name, local);
        }
        call.legacyLocalCount = legacyLocalCount;
        auto& variants = cachedDefinition.variants;
        const auto cached = variants.find(signature);
        if (cached != variants.end())
        {
            if (activeDepth + cached->second.depth > 32)
                return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                    "template call exceeds depth limit (32)");
            call.program = cached->second.program;
            if (!activeTemplates_.empty())
                activeTemplates_.back().second = std::max(activeTemplates_.back().second,
                    cached->second.depth + activeTemplates_.back().first->CallDepthCost());
            return true;
        }
        auto program = std::make_shared<AlgorithmSemanticResolvedTemplate>();
        program->body = definition.body;
        const auto callerSlots = nextContextSlot_;
        const auto* callerParameters = templateParameterTypes_;
        const auto* callerStaticArguments = templateStaticArguments_;
        const auto callerCaptureCount = templateCaptureCount_;
        const auto* callerColliding = templateColliding_;
        templateCaptureCount_ = static_cast<std::uint32_t>(call.captures.size());
        nextContextSlot_ = templateCaptureCount_ + 1;
        templateParameterTypes_ = &definition.parameterTypes;
        templateStaticArguments_ = &staticArguments;
        templateColliding_ = &colliding;
        activeTemplates_.emplace_back(&definition, definition.CallDepthCost());
        const bool resolved = ResolveBlock(program->body, std::move(captured), target);
        program->contextSlotCount = nextContextSlot_;
        const auto depth = activeTemplates_.back().second;
        activeTemplates_.pop_back();
        nextContextSlot_ = callerSlots;
        templateParameterTypes_ = callerParameters;
        templateStaticArguments_ = callerStaticArguments;
        templateCaptureCount_ = callerCaptureCount;
        templateColliding_ = callerColliding;
        if (!resolved)
            return Reject(AlgorithmSemanticBuildIssueCode::InvalidEffect, block.sourceSpan,
                "while resolving template call '" + definition.identity + "'");
        if (!activeTemplates_.empty())
            activeTemplates_.back().second = std::max(activeTemplates_.back().second,
                depth + activeTemplates_.back().first->CallDepthCost());
        call.program = program;
        variants.emplace(std::move(signature), AlgorithmSemanticResolutionCache::Resolved{std::move(program), depth});
        return true;
    }
    bool ResolveBlock(
            AlgorithmSemanticEffectBlock& block,
            ContextBindings bindings,
            const std::optional<ContextBinding>& parent
            )
    {
    struct Frame
    {
        AlgorithmSemanticEffectBlock* block;
        ContextBindings bindings;
        std::optional<ContextBinding> parent;
        ContextBinding current;
        std::size_t next = 0;
        bool entered = false;
    };

    std::vector<Frame> work;

    work.push_back({
        &block,
        std::move(bindings),
        parent
    });

    while (!work.empty())
    {
        Frame& frame = work.back();
        auto& currentBlock = *frame.block;

        if (!frame.entered)
        {
            if (currentBlock.templateCall
                && (currentBlock.scope.root
                        != AlgorithmSemanticScopeRootKind::Current
                    || !currentBlock.effects.empty()
                    || !currentBlock.blocks.empty()
                    || !currentBlock.sequence.empty()
                    || currentBlock.selectionStream
                    || !currentBlock.weights.empty()))
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    currentBlock.sourceSpan,
                    "template call requires a current-scope stub "
                    "without other effects"
                );
            }

            if (currentBlock.requireTrigger
                && !currentBlock.trigger)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    currentBlock.sourceSpan,
                    "Required Trigger is missing"
                );
            }

            if (currentBlock.maximumMatches
                && currentBlock.minimumMatches
                    > *currentBlock.maximumMatches)
            {
                return Reject(
                    AlgorithmSemanticBuildIssueCode::InvalidEffect,
                    currentBlock.sourceSpan,
                    "Effect Scope minimum_matches exceeds "
                    "maximum_matches"
                );
            }

            if (currentBlock.selectionStream
                || !currentBlock.weights.empty())
            {
                if (!currentBlock.selectionStream
                    || currentBlock.weights.empty()
                    || currentBlock.weights.size()
                        != currentBlock.blocks.size()
                    || !currentBlock.effects.empty()
                    || !currentBlock.sequence.empty())
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidEffect,
                        currentBlock.sourceSpan,
                        "weighted selection requires an explicit "
                        "RNG stream and one weight per branch, "
                        "without effects or sequence"
                    );
                }

                std::uint64_t total = 0;

                for (const auto weight : currentBlock.weights)
                {
                    if (weight
                        > std::numeric_limits<std::uint64_t>::max()
                            - total)
                    {
                        return Reject(
                            AlgorithmSemanticBuildIssueCode::InvalidEffect,
                            currentBlock.sourceSpan,
                            "weighted selection total overflows"
                        );
                    }

                    total += weight;
                }

                if (total == 0)
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidEffect,
                        currentBlock.sourceSpan,
                        "weighted selection requires a positive total weight"
                    );
                }
            }
            if (!currentBlock.sequence.empty())
            {
                std::vector<bool> seenEffects(
                    currentBlock.effects.size(), false
                );
                std::vector<bool> seenBlocks(
                    currentBlock.blocks.size(), false
                );

                for (const auto& step : currentBlock.sequence)
                {
                    std::vector<bool>& seen =
                        step.kind
                            == AlgorithmSemanticEffectBlock::StepKind::Effect
                        ? seenEffects
                        : seenBlocks;

                    if (step.index >= seen.size()
                        || seen[step.index])
                    {
                        return Reject(
                            AlgorithmSemanticBuildIssueCode::InvalidEffect,
                            currentBlock.sourceSpan,
                            "Semantic Effect sequence has an "
                            "invalid or duplicate step"
                        );
                    }

                    seen[step.index] = true;
                }

                if (std::find(
                        seenEffects.begin(),
                        seenEffects.end(),
                        false
                    ) != seenEffects.end()
                    || std::find(
                        seenBlocks.begin(),
                        seenBlocks.end(),
                        false
                    ) != seenBlocks.end())
                {
                    return Reject(
                        AlgorithmSemanticBuildIssueCode::InvalidEffect,
                        currentBlock.sourceSpan,
                        "Semantic Effect sequence omits an "
                        "Effect or nested block"
                    );
                }
            }

            if (!ResolveScope(
                    currentBlock.scope,
                    frame.bindings,
                    frame.parent,
                    frame.current))
            {
                return false;
            }

            if (currentBlock.trigger
                && !ResolvePredicate(
                    *currentBlock.trigger,
                    frame.bindings,
                    frame.current))
            {
                return false;
            }

            if (currentBlock.templateCall)
            {
                if (!ResolveTemplateCall(
                    currentBlock,
                    frame.bindings,
                    frame.current))
                {
                    return false;
                }

                work.pop_back();
                continue;
            }

            frame.entered = true;
        }
        if (!currentBlock.sequence.empty())
        {
            if (frame.next == currentBlock.sequence.size())
            {
                work.pop_back();
                continue;
            }

            const auto step =
                currentBlock.sequence[frame.next++];

            if (step.kind
                == AlgorithmSemanticEffectBlock::StepKind::Effect)
            {
                if (!ResolveEffect(
                    currentBlock.effects[step.index],
                    frame.bindings,
                    frame.current))
                {
                    return false;
                }
            }
            else
            {
                auto* child =
                    &currentBlock.blocks[step.index];

                Frame next{
                    child,
                    frame.bindings,
                    frame.current
                };

                work.push_back(std::move(next));
            }

            continue;
        }
        if (frame.next < currentBlock.effects.size())
        {
            if (!ResolveEffect(
                    currentBlock.effects[frame.next++],
                    frame.bindings,
                    frame.current))
            {
                return false;
            }

            continue;
        }
        const std::size_t childIndex =
            frame.next - currentBlock.effects.size();

        if (childIndex < currentBlock.blocks.size())
        {
            ++frame.next;

            auto* child =
                &currentBlock.blocks[childIndex];

            Frame next{
                child,
                frame.bindings,
                frame.current
            };

            work.push_back(std::move(next));
            continue;
        }
        work.pop_back();
    }
    return true;
}
    static const CompiledMechanismLayout& NoInvocation()
    {
        static const CompiledMechanismLayout empty{};
        return empty;
    }
    const CompiledMechanismLayout& invocationLayout_;
    const FrozenRuntimeCatalog& catalog_;
    AlgorithmSemanticBuildReport& report_;
    bool hasInvocation_ = true;
    bool stagedReads_ = false;
    std::optional<AlgorithmSemanticQuerySubject> subject_;
    std::uint32_t nextContextSlot_ = 0;
    std::size_t expressionDepth_ = 0;
    AlgorithmSemanticResolutionCache localCache_;
    AlgorithmSemanticResolutionCache& cache_;
    AlgorithmSemanticResolutionCache::Definitions* templateDefinitions_ = nullptr;
    std::vector<std::pair<const AlgorithmSemanticEffectTemplate*, std::size_t>> activeTemplates_;
    const std::vector<MechanismValueKind>* templateParameterTypes_ = nullptr;
    const AlgorithmSemanticResolutionCache::StaticArguments* templateStaticArguments_ = nullptr;
    std::uint32_t templateCaptureCount_ = 0;
    // Inside a template: the caller names, counted by the call that entered
    // it, which the body may bind again. Null outside templates.
    const std::set<std::string>* templateColliding_ = nullptr;
};

}

bool ResolveQuerySemanticExpression(
    const AlgorithmSemanticExpression& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticQueryExpression& output,
    AlgorithmSemanticBuildReport& report)
{
    output = {};
    output.expression = source;
    report = {};
    if (!catalog.IsFrozen())
    {
        report.issues.push_back({AlgorithmSemanticBuildIssueCode::InvalidSourceProgram, {},
            "Query expression requires a frozen Catalog"});
        output = {};
        return false;
    }
    const bool validSubject =
        (subject.kind == AlgorithmSemanticScopeSubjectKind::Entity && subject.referenceKind == MechanismReferenceKind::Entity)
        || (subject.kind == AlgorithmSemanticScopeSubjectKind::Relation && subject.referenceKind == MechanismReferenceKind::Relation)
        || (subject.kind == AlgorithmSemanticScopeSubjectKind::MechanismInstance && subject.referenceKind == MechanismReferenceKind::MechanismInstance)
        || (subject.kind == AlgorithmSemanticScopeSubjectKind::StaticDefinition && subject.referenceKind == MechanismReferenceKind::StaticDefinition)
        || (subject.kind == AlgorithmSemanticScopeSubjectKind::Value && subject.referenceKind == MechanismReferenceKind::Custom);
    if (!validSubject || (subject.referenceType && *subject.referenceType == 0))
    {
        report.issues.push_back({AlgorithmSemanticBuildIssueCode::InvalidScope, {},
            "Query expression subject requires a consistent reference kind and type"});
        output = {};
        return false;
    }
    if (!SemanticResolver(subject, catalog, report).ResolveStandaloneExpression(output))
    {
        output = {};
        return false;
    }
    return true;
}

bool ResolveAlgorithmSemanticProgram(
    const AlgorithmSemanticProgram& source,
    const CompiledMechanismLayout& invocationLayout,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticProgram& output,
    AlgorithmSemanticBuildReport& report,
    AlgorithmSemanticResolutionCache* cache
)
{
    output = source;
    report = {};
    output.resolved = false;
    if (!SemanticResolver(invocationLayout, catalog, report, cache).Resolve(output))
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
    AlgorithmSemanticBuildReport& report,
    AlgorithmSemanticResolutionCache* cache
)
{
    output = {};
    AlgorithmSemanticContextTransaction resolved;
    if (!ResolveQuerySemanticPredicate(precondition, subject, catalog, resolved.precondition, report)
        || !ResolveContextSemanticEffects(effects, subject, catalog, resolved.effects, report, cache))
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
    AlgorithmSemanticBuildReport& report,
    AlgorithmSemanticResolutionCache* cache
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
    if (!SemanticResolver(subject, catalog, report, cache).ResolveStandaloneEffects(output))
    {
        output = {};
        return false;
    }
    return true;
}

}
