#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "mechanism_ids.hpp"
#include "mechanism_lifecycle.hpp"
#include "mechanism_value.hpp"
#include "runtime_capability_contract.hpp"
#include "source_provenance.hpp"

namespace dillen::kernel {

struct AlgorithmSemanticProgram;

using AlgorithmSourcePosition = source::SourceLocation;
using AlgorithmSourceSpan = source::SourceSpan;

enum class AlgorithmEntryPoint : std::uint32_t
{
    None = 0,
    Create = 1U << 0U,
    Tick = 1U << 1U,
    Event = 1U << 2U,
    Command = 1U << 3U,
    Destroy = 1U << 4U
};

AlgorithmEntryPoint operator|(
    AlgorithmEntryPoint first,
    AlgorithmEntryPoint second
) noexcept;
bool HasAlgorithmEntryPoint(
    AlgorithmEntryPoint value,
    AlgorithmEntryPoint flag
) noexcept;

enum class AlgorithmInstructionKind
{
    SetField,
    AddField,
    TransitionLifecycle,
    CreateEntity,
    SetComponentField,
    AddRelation,
    RemoveRelation,
    SpawnMechanism,
    ScheduleEvent,
    CancelEvent,
    CreateRngStream,
    AdvanceRngStream,
    InvokeCapability,
    // Appended, never inserted. The compile golden proves that adding these
    // leaves every existing construct's lowering byte-identical.
    SetFieldComputed,
    AddFieldComputed,
    // Cancels this instance's pending Scheduled Events of one type. Distinct
    // from CancelEvent, which names a single event by the sequence number the
    // Inbox assigns at commit time -- a number the VM can never learn, which
    // is why cancel-by-sequence has no DSL syntax and this does.
    CancelEventsByType,
    // Writes a computed expression into an Entity Component field.
    //
    // Reading an Entity Component from a Mechanism has worked since the read
    // paths landed; writing one back could only ever store a literal. A
    // national treasury could be read as income and never spent. This closes
    // that asymmetry, and needs no new World command: ComponentSetFieldCommand
    // already exists and the save format does not move.
    SetComponentFieldComputed,
    // The same two writes, addressing the Entity through a role slot instead
    // of naming an Entity Definition.
    //
    // Naming a Definition is what a Content Package does; it identifies one
    // concrete entity in one concrete world. A Mechanism Package that writes
    // that name into an algorithm has hard-coded a game element, which is the
    // one thing the layering exists to prevent -- and it does it silently,
    // because the Package's declared dependencies never mention the Package
    // that owns the name. Addressing through a role keeps the mechanism
    // generic: Content binds the slot, the mechanism only knows the slot.
    SetComponentFieldByRole,
    SetComponentFieldByRoleComputed
};

enum class AlgorithmQueryKind
{
    EntityType,
    ComponentType,
    RelationType,
    MechanismType
};

// Where a run-time operand is read from.
//
// Until now the only operands were a compile-time constant and the scheduled
// event payload, which is why the DSL could express "add 1" and nothing else:
// no instruction could read a value. These are the roots of a read path.
//
// A Mechanism Instance owns fields and role slots; it does NOT own Components
// -- those belong to Entities. So reaching a Component always starts at a role
// slot that references an Entity, and a Relation hop always starts from such an
// Entity. That ordering is forced by the data model, not chosen.
enum class AlgorithmReadRoot
{
    Constant,
    EventPayload,
    SelfField,
    RoleTarget,
    // The Entity this evaluation was handed.
    //
    // Appended, never inserted -- the compile golden holds every existing
    // construct to the same bytes.
    //
    // The other four roots are all relative to a Mechanism Instance, which is
    // right for an algorithm and useless to anything that reads the world
    // without being a mechanism. A read that starts at a given Entity is not
    // a new kind of read; it is the one root this path could not name.
    //
    // An algorithm cannot use it: nothing hands an algorithm a subject, so the
    // compiler refuses it there. What can is a projection -- something that
    // asks the same question of each of fourteen thousand provinces in turn.
    SubjectEntity
};

// A role slot holds a list of references, and a Relation hop widens that list
// again, so a path can name many values. The reducer says what a set of values
// means -- which is why aggregation is not a separate feature bolted on, but
// the multi-valued case of an ordinary read.
enum class AlgorithmReduce
{
    // Exactly one value must be reachable; anything else is a Fault. The
    // explicit scalar form, so "there happened to be two" never silently
    // becomes "the first one".
    RequireOne,
    Sum,
    Count,
    Minimum,
    Maximum,
    Collect,
    Index,
    CollectFirst
};

enum class AlgorithmRelationDirection
{
    Outgoing,
    Incoming
};

// Terminal read on whatever the path arrives at.
enum class AlgorithmReadTerminal
{
    // The path stops at the root value itself (Constant / EventPayload).
    Value,
    // Referenced Mechanism Instance's field slot.
    MechanismField,
    // Referenced Entity's Component field slot.
    ComponentField
};

struct AlgorithmReadPathDefinition
{
    AlgorithmReadRoot root = AlgorithmReadRoot::Constant;
    MechanismValue constant;
    std::string selfField;
    std::string role;
    bool traverseRelation = false;
    RelationTypeId relationType;
    AlgorithmRelationDirection direction =
        AlgorithmRelationDirection::Outgoing;
    AlgorithmReadTerminal terminal = AlgorithmReadTerminal::Value;
    ComponentTypeId component;
    std::string componentField;
    std::string targetField;
    AlgorithmReduce reduce = AlgorithmReduce::RequireOne;
};

enum class AlgorithmBinaryOperator
{
    Add,
    Subtract,
    Multiply,
    Divide,
    Minimum,
    Maximum
};

enum class AlgorithmCompareOperator
{
    Equal,
    NotEqual,
    Less,
    LessOrEqual,
    Greater,
    GreaterOrEqual
};

// FROZEN ORDER for the four original kinds -- they are the on-disk tags of
// nothing, but they are the compile golden's tags of everything. Append only.
enum class AlgorithmConditionKind
{
    SelfFieldEquals,
    QueryCountAtLeast,
    ScheduledEventTypeEquals,
    RngModuloEquals,
    // Both sides are read paths, so this subsumes SelfFieldEquals -- which is
    // kept because existing content compiles to it and must keep compiling to
    // exactly the same bytes.
    Compare
};

struct AlgorithmConditionDefinition
{
    AlgorithmConditionKind kind = AlgorithmConditionKind::SelfFieldEquals;
    std::string field;
    MechanismValue value;
    AlgorithmQueryKind queryKind = AlgorithmQueryKind::EntityType;
    std::uint64_t queryType = 0;
    std::uint64_t minimumCount = 0;
    AlgorithmEventTypeId eventType;
    RngStreamId rngStream;
    std::uint64_t rngOffset = 0;
    std::uint64_t rngModulo = 1;
    std::uint64_t rngEquals = 0;
    // kind == Compare
    AlgorithmReadPathDefinition left;
    AlgorithmReadPathDefinition right;
    AlgorithmCompareOperator compare = AlgorithmCompareOperator::Equal;
    AlgorithmSourceSpan sourceSpan;
};

struct AlgorithmInstructionDefinition
{
    AlgorithmInstructionKind kind = AlgorithmInstructionKind::SetField;
    std::string field;
    MechanismValue operand;
    MechanismLifecycleState lifecycle = MechanismLifecycleState::Created;
    std::vector<AlgorithmConditionDefinition> conditions;
    EntityDefinitionId entityDefinition;
    EntityId entity;
    ComponentTypeId component;
    std::string componentField;
    RelationTypeId relationType;
    EntityId sourceEntity;
    EntityId targetEntity;
    RelationId relation;
    MechanismSpawnDefinitionId spawn;
    AlgorithmEventTypeId eventType;
    std::uint64_t dueTickOffset = 1;
    std::int32_t priority = 0;
    MechanismValue payload;
    bool payloadComputed = false;
    AlgorithmReadPathDefinition payloadSource;
    std::uint64_t eventSequence = 0;
    RngStreamId rngStream;
    std::uint64_t rngSeed = 0;
    std::uint64_t rngCount = 0;
    std::string capabilityName;
    bool operandFromPayload = false;
    // invoke_capability: empty targetRoleName = broadcast to every provider;
    // a role name = deliver only to the instance bound to that role slot on
    // the invoking mechanism. capabilityVersions is the requested contract
    // version range ({1, open} when the author omits `version`).
    std::string targetRoleName;
    CapabilityVersionRange capabilityVersions;
    // kind == SetFieldComputed / AddFieldComputed
    AlgorithmReadPathDefinition left;
    AlgorithmReadPathDefinition right;
    bool hasRight = false;
    AlgorithmBinaryOperator binaryOperator = AlgorithmBinaryOperator::Add;
    // kind == CancelEventsByType reuses `eventType`.
    AlgorithmSourceSpan sourceSpan;

    static AlgorithmInstructionDefinition SetField(
        std::string field,
        MechanismValue value
    );
    static AlgorithmInstructionDefinition AddField(
        std::string field,
        MechanismValue value
    );
    static AlgorithmInstructionDefinition TransitionLifecycle(
        MechanismLifecycleState lifecycle
    );
};

struct AlgorithmProgramDefinition
{
    std::map<
        AlgorithmEntryPoint,
        std::vector<AlgorithmInstructionDefinition>
    > stages;
};

// FROZEN ORDER. These are the tags the compile golden pins, so an insertion or
// a reorder rewrites the lowering of content that did not change. Append only.
enum class AlgorithmBytecodeOpcode
{
    SetFieldConstant,
    AddIntegerConstant,
    AddDecimalConstant,
    TransitionLifecycle,
    CreateEntity,
    SetComponentFieldConstant,
    AddRelation,
    RemoveRelation,
    SpawnMechanism,
    ScheduleEvent,
    CancelEvent,
    CreateRngStream,
    AdvanceRngStream,
    InvokeCapability,
    // Appended 2026-08-31. The *Constant opcodes above stay exactly as they
    // are: existing content keeps lowering to them, which is what the compile
    // golden holding at 1617 bytes proves.
    SetFieldComputed,
    AddFieldComputed,
    // Expands at run time into one CancelEvent per matching pending event, so
    // it needs no new World command and no save-format change.
    CancelEventsByType,
    // Appended 2026-09-01. SetComponentFieldConstant above is untouched, so
    // every Package that writes a literal into a Component keeps lowering to
    // exactly the same bytes.
    SetComponentFieldComputed,
    // Appended 2026-09-01. Role-addressed forms; the Entity comes from a role
    // slot at run time instead of being baked into the instruction.
    SetComponentFieldByRoleConstant,
    SetComponentFieldByRoleComputed
};

// Slot-resolved read path. Names have become slots, so nothing here needs a
// string lookup at run time.
struct CompiledAlgorithmReadPath
{
    AlgorithmReadRoot root = AlgorithmReadRoot::Constant;
    MechanismValue constant;
    MechanismFieldSlotId selfField;
    MechanismRoleSlotId role;
    bool traverseRelation = false;
    RelationTypeId relationType;
    AlgorithmRelationDirection direction =
        AlgorithmRelationDirection::Outgoing;
    AlgorithmReadTerminal terminal = AlgorithmReadTerminal::Value;
    ComponentTypeId component;
    ComponentFieldSlotId componentField;
    MechanismFieldSlotId targetField;
    AlgorithmReduce reduce = AlgorithmReduce::RequireOne;
    // Resolved terminal kind. Null means the value is invocation-dependent
    // (currently EventPayload) and must be checked at evaluation time.
    MechanismValueKind valueKind = MechanismValueKind::Null;
};

struct CompiledAlgorithmCondition
{
    AlgorithmConditionKind kind = AlgorithmConditionKind::SelfFieldEquals;
    MechanismFieldSlotId field;
    MechanismValue value;
    AlgorithmQueryKind queryKind = AlgorithmQueryKind::EntityType;
    std::uint64_t queryType = 0;
    std::uint64_t minimumCount = 0;
    AlgorithmEventTypeId eventType;
    RngStreamId rngStream;
    std::uint64_t rngOffset = 0;
    std::uint64_t rngModulo = 1;
    std::uint64_t rngEquals = 0;
    // kind == Compare
    CompiledAlgorithmReadPath left;
    CompiledAlgorithmReadPath right;
    AlgorithmCompareOperator compare = AlgorithmCompareOperator::Equal;
};

struct AlgorithmBytecodeInstruction
{
    AlgorithmBytecodeOpcode opcode =
        AlgorithmBytecodeOpcode::SetFieldConstant;
    MechanismFieldSlotId field;
    MechanismValue operand;
    MechanismLifecycleState lifecycle = MechanismLifecycleState::Created;
    std::vector<CompiledAlgorithmCondition> conditions;
    EntityDefinitionId entityDefinition;
    EntityId entity;
    // No Component Schema version travels with these two.
    //
    // It could not: a role-addressed write does not know which Entity it will
    // reach until run time, and Entities declare their own Component versions.
    // What makes the pair sufficient is the compile-time rule that a composed
    // Ruleset selects exactly ONE version per Component Type
    // (ComponentSchemaVersionAmbiguous), so type plus slot is unambiguous by
    // construction rather than by hope.
    ComponentTypeId component;
    ComponentFieldSlotId componentField;
    RelationTypeId relationType;
    EntityId sourceEntity;
    EntityId targetEntity;
    RelationId relation;
    MechanismSpawnDefinitionId spawn;
    AlgorithmEventTypeId eventType;
    std::uint64_t dueTickOffset = 1;
    std::int32_t priority = 0;
    MechanismValue payload;
    bool payloadComputed = false;
    CompiledAlgorithmReadPath payloadSource;
    std::uint64_t eventSequence = 0;
    RngStreamId rngStream;
    std::uint64_t rngSeed = 0;
    std::uint64_t rngCount = 0;
    CapabilityId capability;
    AlgorithmEventTypeId capabilityDeliveryType;
    bool operandFromPayload = false;
    // invoke_capability: empty targetRoleSlot = broadcast; a resolved role slot
    // = deliver only to the instance in that slot on the invoking mechanism.
    // capabilityVersion is the concrete contract version the compiler resolved.
    MechanismRoleSlotId targetRoleSlot;
    std::uint32_t capabilityVersion = 0;
    // opcode == SetFieldComputed / AddFieldComputed /
    // SetComponentFieldComputed. `hasRight` distinguishes a single read from a
    // binary operation, so "copy this value" does not have to be spelled as
    // "add zero".
    CompiledAlgorithmReadPath left;
    CompiledAlgorithmReadPath right;
    bool hasRight = false;
    AlgorithmBinaryOperator binaryOperator = AlgorithmBinaryOperator::Add;
    // opcode == SetComponentFieldComputed: the declared kind of the
    // destination Component field.
    //
    // A computed write into a Mechanism field can read the destination's kind
    // off the instance's own value at run time. A Component field is on
    // another object entirely, so the VM would have to go find it and would
    // still be guessing when the Component is absent. The compiler already
    // resolved the layout to assign the Slot, so it records the kind there and
    // the VM quantises against a fact rather than an observation.
    MechanismValueKind componentFieldKind = MechanismValueKind::Null;
    // Where the authored instruction that produced this one was written.
    //
    // Carried down from AlgorithmInstructionDefinition, which has had a span
    // all along -- the compiler simply stopped at the bytecode, so a fault at
    // instruction seven could name an opcode and never a line. Bytecode is
    // exactly where that hurts most: by the time it executes there is no
    // document, no parser and no name, only slots.
    AlgorithmSourceSpan sourceSpan;
};

struct CompiledAlgorithmProgram
{
    MechanismDefinitionId definition;
    AlgorithmId algorithm;
    std::uint32_t algorithmVersion = 0;
    std::map<
        AlgorithmEntryPoint,
        std::vector<AlgorithmBytecodeInstruction>
    > stages;
    std::shared_ptr<const AlgorithmSemanticProgram> semanticProgram;

    const std::vector<AlgorithmBytecodeInstruction>* FindStage(
        AlgorithmEntryPoint entryPoint
    ) const;
};

// Per-instruction shape check (field/operand/id presence, condition operands).
// Does not resolve names against a catalog -- that is the Runtime Compiler's
// job. Shared by IsValidAlgorithmProgram and the controlled-script validator.
bool IsValidAlgorithmInstruction(
    const AlgorithmInstructionDefinition& instruction
) noexcept;

bool IsValidAlgorithmProgram(
    const AlgorithmProgramDefinition& program,
    AlgorithmEntryPoint entryPoints
) noexcept;

}
