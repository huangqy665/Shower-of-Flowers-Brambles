#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "static_definition.hpp"

namespace dillen::kernel {

// One authored static Definition before composition.
//
// `base` is the only composition edge this language has: at most one parent,
// named by the author and resolved once at load time. There is deliberately no
// multiple inheritance, no mixin list and no ordering-sensitive override stack
// -- a second edge would immediately raise a precedence question that cannot be
// answered without inventing rules that are much harder to take back than to
// add later.
struct StaticDefinitionDraft
{
    StaticDefinition definition;
    // A default-constructed id means "no base".
    StaticDefinitionId base;
    // A template, not a Definition. It is exempt from required-field
    // completeness (that is the whole point: it carries the fields its
    // children share, not a usable object), and it never becomes a concrete
    // Definition -- so no Ruleset can select it, no closure can reach it and
    // no Frozen Runtime Catalog ever contains it.
    bool abstractTemplate = false;
};

enum class StaticDefinitionCompositionIssueCode
{
    DuplicateDraft,
    BaseMissing,
    BaseTypeMismatch,
    BaseSchemaVersionMismatch,
    BaseCycle,
    BaseChainTooDeep
};

// A base chain longer than this is rejected rather than followed.
//
// Cycles are already caught, so this only bounds an acyclic chain -- but the
// bulk form is generated, and a generator is exactly what produces a chain
// tens of thousands deep by accident. Bounding it keeps a bad source file a
// diagnostic instead of a blown stack, the same reason the parser bounds value
// nesting. Far above anything an authored hierarchy needs.
inline constexpr std::size_t kMaximumStaticDefinitionBaseDepth = 64;

struct StaticDefinitionCompositionIssue
{
    StaticDefinitionCompositionIssueCode code =
        StaticDefinitionCompositionIssueCode::BaseMissing;
    StaticDefinitionId definition;
    StaticDefinitionId base;
};

struct StaticDefinitionCompositionReport
{
    std::vector<StaticDefinitionCompositionIssue> issues;

    bool Success() const noexcept;
};

// Flattens every draft's base chain and returns the concrete Definitions.
//
// The merge rule is whole-field replacement at the top level, and nothing
// else. A field the child declares replaces the base's value for that field
// entirely -- including when both sides are lists or objects. Nothing is
// merged element-wise, no list is appended to, and no object key is reached
// into. That is the one semantic this language has, chosen because every
// deep-merge variant makes "what does this Definition actually hold" a
// question that can only be answered by replaying an override stack, and
// because a shallow rule can later grow explicit merge operators while a deep
// rule can never be tightened without breaking content that relied on it.
//
// Resolution is a memoized walk over the base edges, so it does not depend on
// the order drafts arrive in; output is sorted by StaticDefinitionId. Cycles,
// missing bases and bases that disagree about type or schema version are
// reported rather than resolved. Abstract drafts are resolved (their children
// need their fields) but never emitted.
//
// `extends` leaves no runtime trace: the returned Definitions carry the merged
// values directly, so composition creates no reference, no closure edge and no
// reason for a base to reach a build that did not separately ask for it.
bool ComposeStaticDefinitions(
    const std::vector<StaticDefinitionDraft>& drafts,
    std::vector<StaticDefinition>& output,
    StaticDefinitionCompositionReport& report
);

}
