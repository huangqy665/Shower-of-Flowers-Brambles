#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "algorithm_execution_budget.hpp"
#include "algorithm_semantic_ir.hpp"
#include "deterministic_rng.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_instance.hpp"
#include "world_query_snapshot.hpp"

namespace dillen::runtime {

// One subject a Scope resolved to -- and, when it is the Query's own subject,
// one the caller supplied.
//
// `value` is populated only for the Value kind; the other kinds carry an
// identity, and what to read off it is the caller's question.
struct SemanticScopeSubject
{
    kernel::AlgorithmSemanticScopeSubjectKind kind =
        kernel::AlgorithmSemanticScopeSubjectKind::Value;
    std::uint64_t type = 0;
    std::uint64_t id = 0;
    kernel::MechanismValue value;
    std::optional<std::int64_t> graphDistance = std::nullopt;
};

// What evaluating a Scope actually needs -- and nothing else.
//
// The Semantic IR's Scope / Filter / Predicate machinery was written inside
// the Algorithm executor and has only ever been reachable from an Algorithm
// invocation. Presentation, which needs the same machinery to express a
// binding richer than "one subject, one optional relation hop, one field",
// could not reach it: the executor's entry points all take an
// AlgorithmInvocationContext, and that carries an invoking Mechanism instance
// by reference -- a thing a Presentation Query does not have and cannot
// invent.
//
// The obvious way out is the wrong one. Writing a second Scope evaluator for
// Presentation would give the project two answers to "what does this Scope
// mean", and they would agree on the day they were written and not much
// after. The whole point of a Query Program is that an Algorithm and a Panel
// read the world through the same code.
//
// So the context narrows instead. Everything an Algorithm has that a Query
// does not -- the invoking instance, the event being handled, the RNG stream
// -- is a POINTER here, and null is a legitimate state. A Scope that reaches
// for one it was not given faults with a message naming what was missing,
// rather than quietly reading zero. That is the difference between "this
// Query cannot use `self`" and "this Query says `self` is 0".
//
// `subject` is what a Presentation Query roots on. An Algorithm leaves it
// null; a Query leaves `instance` null. Nothing forbids both, and the map
// mode path already passes a subject entity alongside a synthetic instance.
struct SemanticQueryContext
{
    const WorldQuerySnapshot& query;
    const kernel::MechanismQuerySnapshot& snapshot;
    const kernel::FrozenRuntimeCatalog& catalog;
    AlgorithmExecutionBudget& budget;

    const kernel::MechanismInstance* instance = nullptr;
    // The deterministic RNG. Null outside an Algorithm, which makes the
    // RngModuloEquals predicate unavailable -- correctly: a Panel that could
    // draw from the world's RNG would advance a stream by rendering.
    const kernel::DeterministicRngSnapshot* rng = nullptr;
    // The scheduled event being handled, for event-payload expressions.
    const kernel::ScheduledAlgorithmEvent* scheduledEvent = nullptr;
    // What the `subject` Scope root resolves to: the province being coloured,
    // the instance the panel is showing. Empty in an Algorithm, which has an
    // invocation instead.
    //
    // Typed rather than an EntityId, because a Query Binding's subject is not
    // always an entity -- a panel can be bound to a Mechanism instance or a
    // Static Definition, and the Scope machinery distinguishes them.
    std::optional<SemanticScopeSubject> subject;
    std::vector<std::optional<std::vector<kernel::MechanismReference>>> roles;
    const kernel::MechanismValue::Object* inputs = nullptr;
};

}
