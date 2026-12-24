#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "algorithm_registry.hpp"
#include "mechanism_schema.hpp"
#include "ruleset_fingerprint.hpp"

namespace dillen::kernel {

struct CompiledMechanismLayout;
class FrozenRuntimeCatalog;

enum class AlgorithmSemanticBackend
{
    Declarative,
    ControlledScript
};

enum class AlgorithmSemanticCardinality
{
    ExactlyOne,
    ZeroOrOne,
    Many
};

enum class AlgorithmSemanticTypeClass
{
    Unresolved,
    ExactValue,
    Numeric,
    Enumeration,
    Reference,
    List,
    Object
};

struct AlgorithmSemanticType
{
    AlgorithmSemanticTypeClass typeClass =
        AlgorithmSemanticTypeClass::Unresolved;
    MechanismValueKind valueKind = MechanismValueKind::Null;
    AlgorithmSemanticCardinality cardinality =
        AlgorithmSemanticCardinality::ExactlyOne;
    std::optional<MechanismReferenceKind> referenceKind;
    std::optional<std::uint64_t> referenceType;
};

enum class AlgorithmSemanticExpressionKind
{
    Constant,
    EventPayload,
    ReadPath,
    Binary,
    ScopeValue,
    Field,
    List,
    Object,
    ObjectContains,
    ObjectSet,
    ObjectErase,
    ObjectGet,
    Calendar,
    CalendarDate,
    ObjectFilter,
    ListAppend,
    SquareRoot,
    IntegerRange,
    Floor,
    Aggregate,
    GraphDistance,
    DefinitionFields,
    ContextCondition,
    TemplateParameter,
    FifoPartitionFold,
    DecimalMember,
    IntegerQuotient,
    InputParameter,
    SeededStepRounded,
    SeededStepTruncated,
    ScriptCall,
    ContextIdentities,
    ContextData,
    PendingContexts,
    ScriptMap,
    ReferenceKey
};

enum class AlgorithmSemanticDefinitionNumeric
{
    Preserve,
    Decimal
};

enum class AlgorithmSemanticFieldKind
{
    Mechanism,
    Component,
    StaticDefinition
};

using AlgorithmSemanticExpressionNodeId = std::uint32_t;
inline constexpr AlgorithmSemanticExpressionNodeId
    kInvalidAlgorithmSemanticExpressionNode =
        std::numeric_limits<AlgorithmSemanticExpressionNodeId>::max();

struct AlgorithmSemanticAggregate;

struct AlgorithmSemanticExpressionNode
{
    AlgorithmSemanticExpressionKind kind =
        AlgorithmSemanticExpressionKind::Constant;
    AlgorithmSemanticType type;
    std::uint32_t templateParameter = 0;
    MechanismValue constant;
    MechanismValueKind memberKind = MechanismValueKind::Null;
    std::optional<MechanismReferenceKind> memberReferenceKind;
    std::optional<std::uint64_t> memberReferenceType;
    std::shared_ptr<const AlgorithmReadPathDefinition> readPath;
    std::shared_ptr<AlgorithmSemanticAggregate> aggregate;
    AlgorithmBinaryOperator binaryOperator = AlgorithmBinaryOperator::Add;
    AlgorithmSemanticExpressionNodeId left =
        kInvalidAlgorithmSemanticExpressionNode;
    AlgorithmSemanticExpressionNodeId right =
        kInvalidAlgorithmSemanticExpressionNode;
    AlgorithmSemanticExpressionNodeId target =
        kInvalidAlgorithmSemanticExpressionNode;
    std::vector<AlgorithmSemanticExpressionNodeId> elements;
    std::vector<std::string> objectKeys;
    std::string calendarPart;
    std::string contextNamespace;
    std::string contextPredicate;
    AlgorithmSemanticDefinitionNumeric definitionNumeric =
        AlgorithmSemanticDefinitionNumeric::Preserve;
    AlgorithmCompareOperator comparisonOperator = AlgorithmCompareOperator::Equal;
    // Empty means the innermost current Scope. A non-empty name addresses a
    // lexically-visible parent/named Scope frame.
    std::string contextName;
    AlgorithmContextSlotId contextSlot;
    AlgorithmSemanticFieldKind fieldKind =
        AlgorithmSemanticFieldKind::Mechanism;
    ComponentTypeId component;
    StaticDefinitionId staticDefinition;
    std::string fieldName;
    MechanismFieldSlotId mechanismField;
    ComponentFieldSlotId componentField;
    StaticDefinitionFieldSlotId staticDefinitionField;
    std::shared_ptr<const CompiledAlgorithmReadPath> compiledReadPath;
    bool resolved = false;
    AlgorithmSourceSpan sourceSpan;
};

struct AlgorithmSemanticExpression
{
    AlgorithmSemanticExpression() = default;

    AlgorithmSemanticExpression(
        const AlgorithmSemanticExpression&) = default;

    AlgorithmSemanticExpression& operator=(
        const AlgorithmSemanticExpression&);

    AlgorithmSemanticExpression(
        AlgorithmSemanticExpression&&) noexcept = default;

    AlgorithmSemanticExpression& operator=(
        AlgorithmSemanticExpression&&) noexcept;

    ~AlgorithmSemanticExpression() noexcept;

    std::vector<AlgorithmSemanticExpressionNode> nodes;

    AlgorithmSemanticExpressionNodeId root =
        kInvalidAlgorithmSemanticExpressionNode;
};

enum class AlgorithmSemanticScopeRootKind
{
    Invocation,
    Current,
    Named,
    Role,
    EntityType,
    ComponentOwners,
    RelationType,
    MechanismType,
    StaticDefinition,
    // Every Static Definition of one type, in stable id order.
    //
    // Static Definitions were the one typed table with no type-level root:
    // Entity, Relation and Mechanism could all be walked by type, and a
    // Definition could only be reached by naming exactly one of them or by
    // following a reference already stored in a field. That made the shape
    // every reference domain actually needs -- "the rules of this kind that
    // currently apply" -- inexpressible, and the only way around it was to
    // turn each candidate into its own Mechanism Spawn, which multiplies
    // instances by the size of a table that was supposed to be data.
    StaticDefinitionType,
    // What a Query Binding was asked about: the entity being presented or the
    // instance exposed by a client surface.
    //
    // The mirror of Invocation. An Algorithm has an invoking Mechanism and no
    // subject; a Query Binding has a subject and no invocation. Both roots
    // are rejected at RESOLVE time in the context that cannot supply them --
    // an author writing `root = invocation` in a panel binding should be told
    // when the Package loads, not when the panel first draws. The runtime's
    // Unavailable status behind it is the second line, for a Scope that
    // somehow reaches evaluation unresolved.
    Subject,
    Collection,
    Graph
};

enum class AlgorithmSemanticScopeStepKind
{
    Relation,
    RelationEndpoint
};

enum class AlgorithmSemanticRelationEndpoint
{
    Source,
    Target
};

enum class AlgorithmSemanticScopeSubjectKind
{
    Value,
    Entity,
    Relation,
    MechanismInstance,
    StaticDefinition
};

struct AlgorithmSemanticScopeStep
{
    AlgorithmSemanticScopeStepKind kind =
        AlgorithmSemanticScopeStepKind::Relation;
    RelationTypeId relationType;
    std::vector<RelationTypeId> additionalRelations;
    bool bidirectional = false;
    AlgorithmRelationDirection direction =
        AlgorithmRelationDirection::Outgoing;
    AlgorithmSemanticRelationEndpoint endpoint =
        AlgorithmSemanticRelationEndpoint::Target;
    AlgorithmSourceSpan sourceSpan;
};

struct AlgorithmSemanticScopeFilter
{
    AlgorithmSemanticExpression left;
    AlgorithmSemanticExpression right;
    AlgorithmCompareOperator compare = AlgorithmCompareOperator::Equal;
    AlgorithmSourceSpan sourceSpan;
};

enum class AlgorithmSemanticRoleMissingPolicy
{
    Missing,
    Empty,
    Fault
};

struct AlgorithmSemanticContextRole
{
    MechanismRoleSchema schema;
    AlgorithmSemanticRoleMissingPolicy missing =
        AlgorithmSemanticRoleMissingPolicy::Fault;
    AlgorithmSourceSpan sourceSpan;
};

struct AlgorithmSemanticPredicate;

namespace detail {
enum class SemanticOwnedKind : std::uint8_t
{
    Scope,
    Predicate,
    Block
};
struct SemanticOwnedLink
{
    void* node = nullptr;
    SemanticOwnedKind kind = SemanticOwnedKind::Scope;
};
} // namespace detail

enum class AlgorithmSemanticGraphOrder
{
    Default,
    DistanceAscending,
    DistanceDescending
};

struct AlgorithmSemanticScope
{
    AlgorithmSemanticScope() = default;
    AlgorithmSemanticScope(const AlgorithmSemanticScope&);
    AlgorithmSemanticScope& operator=(const AlgorithmSemanticScope&);
    AlgorithmSemanticScope(AlgorithmSemanticScope&&) noexcept;
    AlgorithmSemanticScope& operator=(AlgorithmSemanticScope&&) noexcept;
    ~AlgorithmSemanticScope() noexcept;
    std::optional<AlgorithmSemanticExpression> collection;
    std::optional<AlgorithmSemanticExpression> graphStart;
    std::optional<AlgorithmSemanticExpression> graphGoal;
    std::optional<AlgorithmSemanticExpression> graphCost;
    std::vector<AlgorithmSemanticScope> graphNeighbors;
    std::string graphFrom;
    AlgorithmContextSlotId graphFromSlot;
    std::uint32_t graphNodeLimit = 0;
    bool graphIncludeStart = false;
    AlgorithmSemanticGraphOrder graphOrder = AlgorithmSemanticGraphOrder::Default;
    bool graphDistanceAvailable = false;
    // The binding is lexical. Nested blocks may start from this name, and the
    // parent frame is restored when the block exits.
    std::string name;
    AlgorithmContextSlotId contextSlot;
    AlgorithmSemanticScopeRootKind root =
        AlgorithmSemanticScopeRootKind::Invocation;
    std::string contextName;
    AlgorithmContextSlotId sourceContextSlot;
    std::string role;
    MechanismRoleSlotId roleSlot;
    std::optional<AlgorithmSemanticContextRole> contextRole;
    AlgorithmQueryKind queryKind = AlgorithmQueryKind::EntityType;
    std::uint64_t queryType = 0;
    StaticDefinitionId staticDefinition;
    // Set by the StaticDefinitionType root only. A typed id rather than
    // queryType's raw integer, matching `staticDefinition` above: the four
    // world-object roots share queryKind/queryType because a Query names
    // them, and Static Definitions are not queried, they are selected.
    StaticDefinitionTypeId staticDefinitionType;
    EntityTypeId requiredEntityType;
    std::vector<AlgorithmSemanticScopeStep> steps;
    std::vector<AlgorithmSemanticScopeFilter> filters;
    std::vector<AlgorithmSemanticPredicate> predicates;
    AlgorithmSemanticScopeSubjectKind subjectKind =
        AlgorithmSemanticScopeSubjectKind::Value;
    AlgorithmSemanticType type;
    AlgorithmSourceSpan sourceSpan;
    detail::SemanticOwnedLink destructionParent_{};
    std::size_t destructionNextChild_ = 0;
};

struct AlgorithmSemanticAggregate
{
    AlgorithmSemanticScope scope;
    AlgorithmSemanticExpression value;
    AlgorithmReduce reducer = AlgorithmReduce::Sum;
    bool skipMissing = false;
    std::shared_ptr<AlgorithmSemanticAggregate> destructionNext_;
};

enum class AlgorithmSemanticPredicateKind
{
    Literal,
    Compare,
    And,
    Or,
    Not,
    Exists,
    All,
    Count,
    QueryCountAtLeast,
    ScheduledEventTypeEquals,
    RngModuloEquals
};

enum class AlgorithmSemanticPredicateOutcome
{
    Match,
    NoMatch,
    Missing,
    Empty,
    Fault
};

struct AlgorithmSemanticPredicate
{
    AlgorithmSemanticPredicate() = default;
    AlgorithmSemanticPredicate(const AlgorithmSemanticPredicate&);
    AlgorithmSemanticPredicate& operator=(const AlgorithmSemanticPredicate&);
    AlgorithmSemanticPredicate(AlgorithmSemanticPredicate&&) noexcept;
    AlgorithmSemanticPredicate& operator=(AlgorithmSemanticPredicate&&) noexcept;
    ~AlgorithmSemanticPredicate() noexcept;
    AlgorithmSemanticPredicateKind kind =
        AlgorithmSemanticPredicateKind::Compare;
    AlgorithmConditionKind compatibilityEncoding =
        AlgorithmConditionKind::Compare;
    bool literal = true;
    std::vector<AlgorithmSemanticPredicate> children;
    std::optional<AlgorithmSemanticScope> scope;
    AlgorithmSemanticExpression left;
    AlgorithmSemanticExpression right;
    AlgorithmCompareOperator compare = AlgorithmCompareOperator::Equal;
    AlgorithmQueryKind queryKind = AlgorithmQueryKind::EntityType;
    std::uint64_t queryType = 0;
    std::uint64_t minimumCount = 0;
    std::optional<std::uint64_t> maximumCount;
    AlgorithmEventTypeId eventType;
    RngStreamId rngStream;
    std::uint64_t rngOffset = 0;
    std::uint64_t rngModulo = 1;
    std::uint64_t rngEquals = 0;
    AlgorithmSourceSpan sourceSpan;
    detail::SemanticOwnedLink destructionParent_{};
    std::size_t destructionNextChild_ = 0;
};

enum class AlgorithmSemanticEffectKind
{
    CompatibilityInstruction,
    SetMechanismField,
    AddMechanismField,
    SetComponentField,
    TransitionLifecycle,
    CreateEntity,
    AddRelation,
    RemoveRelation,
    SpawnMechanism,
    ScheduleEvent,
    CancelEventsByType,
    CreateRngStream,
    AdvanceRngStream,
    InvokeCapability,
    DestroyMechanism,
    DestroyEntity,
    CallContext,
    InstantiateEntity,
    SampleInteger,
    InvokeContext
};

struct AlgorithmSemanticEffect
{
    struct InvocationArgument
    {
        enum class Purpose { Input, Entry, Pending };
        std::string name;
        AlgorithmSemanticExpression expression;
        Purpose purpose = Purpose::Input;
    };
    struct CallRole
    {
        enum class Source { Missing, Role, Subject, Target };
        Source source = Source::Missing;
        MechanismRoleSlotId slot;
    };
    AlgorithmSemanticEffectKind kind =
        AlgorithmSemanticEffectKind::CompatibilityInstruction;
    std::shared_ptr<const AlgorithmInstructionDefinition> operation;
    // Empty means the current Scope item. A name addresses a visible frame.
    std::string targetContext;
    AlgorithmContextSlotId targetContextSlot;
    bool broadcastTarget = false;
    std::string sourceContext;
    AlgorithmContextSlotId sourceContextSlot;
    std::string fieldName;
    MechanismFieldSlotId mechanismField;
    ComponentTypeId component;
    ComponentFieldSlotId componentField;
    MechanismLifecycleState lifecycle =
        MechanismLifecycleState::Created;
    EntityDefinitionId entityDefinition;
    std::string resultContext;
    AlgorithmContextSlotId resultContextSlot;
    RelationTypeId relationType;
    MechanismSpawnDefinitionId spawn;
    AlgorithmEventTypeId eventType;
    std::uint64_t dueTickOffset = 1;
    std::string contextNamespace;
    bool callIfEligible = false;
    bool callIfDefined = false;
    bool callIfSubjectMatches = false;
    bool deferInvocation = false;
    ContextProgramId contextProgram;
    std::map<std::string, std::string> callRoles;
    std::vector<CallRole> callRoleSlots;
    std::string invocationEntry;
    std::map<std::string, AlgorithmSemanticExpression> invocationRoles;
    std::vector<InvocationArgument> invocationArguments;
    std::int32_t priority = 0;
    RngStreamId rngStream;
    std::uint64_t rngSeed = 0;
    std::uint64_t rngCount = 0;
    std::string capabilityName;
    CapabilityVersionRange capabilityVersions;
    CapabilityId capability;
    AlgorithmEventTypeId capabilityDeliveryType;
    std::uint32_t capabilityVersion = 0;
    std::shared_ptr<const AlgorithmBytecodeInstruction> compiledOperation;
    bool resolved = false;
    std::optional<AlgorithmSemanticExpression> operand;
    AlgorithmSourceSpan sourceSpan;
};

struct AlgorithmSemanticTemplateCall;

struct AlgorithmSemanticEffectBlock
{
    enum class StepKind
    {
        Effect,
        Block
    };

    struct Step
    {
        StepKind kind = StepKind::Effect;
        std::size_t index = 0;
    };
    AlgorithmSemanticEffectBlock() = default;
    AlgorithmSemanticEffectBlock(const AlgorithmSemanticEffectBlock&);
    AlgorithmSemanticEffectBlock& operator=(const AlgorithmSemanticEffectBlock&);
    AlgorithmSemanticEffectBlock(AlgorithmSemanticEffectBlock&&) noexcept;
    AlgorithmSemanticEffectBlock& operator=(AlgorithmSemanticEffectBlock&&) noexcept;
    ~AlgorithmSemanticEffectBlock() noexcept;
    AlgorithmSemanticScope scope;
    std::optional<AlgorithmSemanticPredicate> trigger;
    bool requireTrigger = false;
    std::uint32_t minimumMatches = 0;
    std::optional<std::uint32_t> maximumMatches;
    std::vector<AlgorithmSemanticEffect> effects;
    std::vector<AlgorithmSemanticEffectBlock> blocks;
    std::vector<Step> sequence;
    RngStreamId selectionStream;
    std::vector<std::uint64_t> weights;
    std::shared_ptr<AlgorithmSemanticTemplateCall> templateCall;
    AlgorithmSourceSpan sourceSpan;
    detail::SemanticOwnedLink destructionParent_{};
    std::size_t destructionNextChild_ = 0;
};

struct AlgorithmSemanticEffectTemplate
{
    std::string identity;
    std::size_t expandedCalls = 0;
    std::vector<MechanismValueKind> parameterTypes;
    AlgorithmSemanticEffectBlock body;
    bool contextProgramBody = false;
    // Set on the copy a resolved call keeps: identity, parameter types,
    // call-depth cost and the defining span, with an empty body. The
    // resolved program carries what runs, so the authored body does not
    // stay resident; resolution rejects a header, it only resolves sources.
    bool runtimeHeader = false;

    std::size_t CallDepthCost() const noexcept
    {
        return contextProgramBody ? 0 : 1;
    }
};

struct AlgorithmSemanticResolvedTemplate
{
    AlgorithmSemanticEffectBlock body;
    std::uint32_t contextSlotCount = 0;
};

struct AlgorithmSemanticTemplateCall
{
    std::shared_ptr<const AlgorithmSemanticEffectTemplate> definition;
    std::string targetContext;
    AlgorithmContextSlotId targetContextSlot;
    std::vector<AlgorithmSemanticExpression> arguments;
    std::shared_ptr<const AlgorithmSemanticResolvedTemplate> program;
    // Only the caller contexts the template (or a template it calls) can
    // name. The frame charge still counts every caller context:
    // legacyLocalCount is how many this call site adds to the ones its
    // enclosing calls already counted.
    std::vector<AlgorithmContextSlotId> captures;
    std::uint32_t legacyLocalCount = 0;
    std::shared_ptr<AlgorithmSemanticTemplateCall> destructionNext_;
};

struct AlgorithmSemanticControl
{
    ControlledScriptInstructionKind kind =
        ControlledScriptInstructionKind::Halt;
    std::string state;
    std::string field;
    MechanismValue operand;
    MechanismLifecycleState lifecycle =
        MechanismLifecycleState::Created;
    std::uint32_t targetInstruction = 0;
    AlgorithmSourceSpan sourceSpan;
};

enum class AlgorithmSemanticStatementKind
{
    Effect,
    Control
};

struct AlgorithmSemanticStatement
{
    AlgorithmSemanticStatementKind kind =
        AlgorithmSemanticStatementKind::Effect;
    AlgorithmSemanticEffectBlock effectBlock;
    AlgorithmSemanticControl control;
    AlgorithmSourceSpan sourceSpan;
};

struct AlgorithmSemanticProgram
{
    bool readOwnWrites = false;
    AlgorithmId algorithm;
    std::string canonicalName;
    std::uint32_t version = 0;
    AlgorithmSemanticBackend backend =
        AlgorithmSemanticBackend::Declarative;
    AlgorithmEntryPoint entryPoints = AlgorithmEntryPoint::None;
    AlgorithmSourceOrigin source;
    std::vector<ControlledScriptStateDefinition> state;
    std::map<
        AlgorithmEntryPoint,
        std::vector<AlgorithmSemanticStatement>
    > stages;
    std::uint32_t contextSlotCount = 0;
    bool resolved = false;
};

enum class AlgorithmSemanticBuildIssueCode
{
    UnsupportedBackend,
    InvalidSourceProgram,
    InvalidExpression,
    InvalidScope,
    InvalidPredicate,
    InvalidEffect,
    TypeMismatch
};

struct AlgorithmSemanticBuildIssue
{
    AlgorithmSemanticBuildIssueCode code =
        AlgorithmSemanticBuildIssueCode::InvalidSourceProgram;
    AlgorithmSourceSpan sourceSpan;
    std::string message;
};

struct AlgorithmSemanticBuildReport
{
    std::vector<AlgorithmSemanticBuildIssue> issues;
    std::vector<AlgorithmSemanticBuildIssue> unavailableOptionalCalls;

    bool Success() const noexcept;
};

bool BuildAlgorithmSemanticProgram(
    const AlgorithmDescriptor& source,
    AlgorithmSemanticProgram& output,
    AlgorithmSemanticBuildReport& report
);

bool MaterializeAlgorithmInstruction(
    const AlgorithmSemanticEffect& source,
    AlgorithmInstructionDefinition& output
);

bool MaterializeAlgorithmEffectBlock(
    const AlgorithmSemanticEffectBlock& source,
    AlgorithmInstructionDefinition& output
);

class AlgorithmSemanticResolutionCache;

std::shared_ptr<AlgorithmSemanticResolutionCache> CreateAlgorithmSemanticResolutionCache();

bool ResolveAlgorithmSemanticProgram(
    const AlgorithmSemanticProgram& source,
    const CompiledMechanismLayout& invocationLayout,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticProgram& output,
    AlgorithmSemanticBuildReport& report,
    AlgorithmSemanticResolutionCache* cache = nullptr
);

// What the `subject` Scope root resolves to in a Query Binding.
//
// Declared by the binding rather than discovered: a Query is compiled once
// and evaluated against many subjects, so the type has to come from the
// declaration. It is the counterpart of the invocation layout an Algorithm
// resolves against.
struct AlgorithmSemanticQuerySubject
{
    AlgorithmSemanticScopeSubjectKind kind =
        AlgorithmSemanticScopeSubjectKind::Entity;
    MechanismReferenceKind referenceKind = MechanismReferenceKind::Entity;
    std::optional<std::uint64_t> referenceType;
    std::vector<AlgorithmSemanticContextRole> roles;
    std::vector<MechanismFieldSchema> inputs;
};

struct AlgorithmSemanticQueryPredicate
{
    AlgorithmSemanticScope subject;
    AlgorithmSemanticPredicate predicate;
    std::uint32_t contextSlotCount = 0;
    bool resolved = false;
    std::vector<MechanismFieldSchema> inputs;
};

struct AlgorithmSemanticQueryExpression
{
    AlgorithmSemanticScope subject;
    AlgorithmSemanticExpression expression;
    std::uint32_t contextSlotCount = 0;
    bool resolved = false;
    std::vector<MechanismFieldSchema> inputs;
};

bool ResolveQuerySemanticExpression(
    const AlgorithmSemanticExpression& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticQueryExpression& output,
    AlgorithmSemanticBuildReport& report
);

bool ResolveQuerySemanticProjection(
    const std::vector<AlgorithmSemanticScope>& scopes,
    const AlgorithmSemanticExpression& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    std::vector<AlgorithmSemanticScope>& resolvedScopes,
    AlgorithmSemanticQueryExpression& output,
    AlgorithmSemanticBuildReport& report
);

struct AlgorithmSemanticContextEffects
{
    AlgorithmSemanticEffectBlock block;
    AlgorithmSemanticQuerySubject subject;
    std::uint32_t contextSlotCount = 0;
    bool resolved = false;
};

struct AlgorithmSemanticContextTransaction
{
    RulesetFingerprint catalogFingerprint;
    AlgorithmSemanticQueryPredicate precondition;
    AlgorithmSemanticContextEffects effects;
    bool resolved = false;
    std::shared_ptr<const AlgorithmSemanticQueryPredicate> sharedPrecondition;

    const AlgorithmSemanticQueryPredicate& Precondition() const noexcept
    {
        return sharedPrecondition ? *sharedPrecondition : precondition;
    }
};

bool ResolveContextSemanticTransaction(
    const AlgorithmSemanticPredicate& precondition,
    const AlgorithmSemanticEffectBlock& effects,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticContextTransaction& output,
    AlgorithmSemanticBuildReport& report,
    AlgorithmSemanticResolutionCache* cache = nullptr
);

bool ResolveContextSemanticEffects(
    const AlgorithmSemanticEffectBlock& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticContextEffects& output,
    AlgorithmSemanticBuildReport& report,
    AlgorithmSemanticResolutionCache* cache = nullptr
);

bool ResolveQuerySemanticPredicate(
    const AlgorithmSemanticPredicate& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticQueryPredicate& output,
    AlgorithmSemanticBuildReport& report
);

// Resolves one Scope with no Algorithm around it.
//
// Same resolver, same rules, same diagnostics as an Algorithm's Scopes -- see
// SemanticQueryContext for why this shares rather than forks.
//
// `contextSlotCount` comes back because the evaluator sizes its frame from
// it, and the Scope's own filters may allocate slots of their own.
bool ResolveQuerySemanticScope(
    const AlgorithmSemanticScope& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    AlgorithmSemanticScope& output,
    std::uint32_t& contextSlotCount,
    AlgorithmSemanticBuildReport& report
);
bool ResolveQuerySemanticScopes(
    const std::vector<AlgorithmSemanticScope>& source,
    const AlgorithmSemanticQuerySubject& subject,
    const FrozenRuntimeCatalog& catalog,
    std::vector<AlgorithmSemanticScope>& output,
    std::uint32_t& contextSlotCount,
    AlgorithmSemanticBuildReport& report
);

}
