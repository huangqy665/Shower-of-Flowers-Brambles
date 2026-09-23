#include "static_definition_composition.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace dillen::kernel {

namespace {

enum class ResolveState
{
    Pending,
    Active,
    Done,
    Failed
};

struct ResolveEntry
{
    const StaticDefinitionDraft* draft = nullptr;
    ResolveState state = ResolveState::Pending;
    // Distance to the root of this entry's base chain. A property of the
    // content alone, unlike how deep the walk below happened to recurse
    // before memoization stopped it -- which is why the depth limit is
    // expressed against this and not against the recursion.
    std::size_t chainDepth = 0;
    std::map<std::string, MechanismValue> fields;
};

void AddIssue(
    StaticDefinitionCompositionReport& report,
    StaticDefinitionCompositionIssueCode code,
    StaticDefinitionId definition,
    StaticDefinitionId base
)
{
    report.issues.push_back({code, definition, base});
}

// Resolves one draft's merged field map, following its base chain.
//
// The chain is walked depth-first with the entry marked Active while it is on
// the stack, which is what turns a cycle into a reported issue instead of a
// stack overflow. Results are memoized, so a base shared by ten thousand rows
// is merged once rather than ten thousand times.
bool Resolve(
    StaticDefinitionId id,
    std::map<StaticDefinitionId, ResolveEntry>& entries,
    StaticDefinitionCompositionReport& report,
    std::size_t depth
)
{
    const auto iterator = entries.find(id);
    if (iterator == entries.end())
    {
        return false;
    }
    ResolveEntry& entry = iterator->second;
    if (entry.state == ResolveState::Done)
    {
        return true;
    }
    if (entry.state == ResolveState::Failed)
    {
        return false;
    }
    if (entry.state == ResolveState::Active)
    {
        AddIssue(
            report,
            StaticDefinitionCompositionIssueCode::BaseCycle,
            id,
            entry.draft->base
        );
        entry.state = ResolveState::Failed;
        return false;
    }

    // Stack safety only. This can never reject content the chain-depth check
    // below would have accepted: the walk recurses at most as far as the true
    // chain depth, so reaching this limit means that depth is at least the
    // limit too. Both report the same thing for the same reason.
    if (depth >= kMaximumStaticDefinitionBaseDepth)
    {
        AddIssue(
            report,
            StaticDefinitionCompositionIssueCode::BaseChainTooDeep,
            id,
            entry.draft->base
        );
        entry.state = ResolveState::Failed;
        return false;
    }

    entry.state = ResolveState::Active;
    const StaticDefinitionDraft& draft = *entry.draft;
    if (!draft.base)
    {
        entry.fields = draft.definition.fields;
        entry.chainDepth = 0;
        entry.state = ResolveState::Done;
        return true;
    }

    const auto baseIterator = entries.find(draft.base);
    if (baseIterator == entries.end())
    {
        AddIssue(
            report,
            StaticDefinitionCompositionIssueCode::BaseMissing,
            id,
            draft.base
        );
        entry.state = ResolveState::Failed;
        return false;
    }
    // A base of another type would be validated against a different Schema,
    // so its fields cannot be known to fit here; a base at another schema
    // version would leave the merged result belonging to neither. Both are
    // rejected rather than coerced. Requiring equality can be relaxed later
    // if a real case appears -- allowing it now could never be tightened.
    const StaticDefinition& baseDefinition = baseIterator->second.draft
        ->definition;
    if (baseDefinition.type != draft.definition.type)
    {
        AddIssue(
            report,
            StaticDefinitionCompositionIssueCode::BaseTypeMismatch,
            id,
            draft.base
        );
        entry.state = ResolveState::Failed;
        return false;
    }
    if (baseDefinition.schemaVersion != draft.definition.schemaVersion)
    {
        AddIssue(
            report,
            StaticDefinitionCompositionIssueCode::BaseSchemaVersionMismatch,
            id,
            draft.base
        );
        entry.state = ResolveState::Failed;
        return false;
    }
    if (!Resolve(draft.base, entries, report, depth + 1))
    {
        entry.state = ResolveState::Failed;
        return false;
    }

    // The real limit, and the one an author sees: this entry's distance to the
    // root of its chain. Measuring the content rather than the walk is what
    // keeps the answer the same whichever draft the caller happened to resolve
    // first -- renaming a Definition must not decide whether its hierarchy
    // compiles.
    const ResolveEntry& baseEntry = entries.find(draft.base)->second;
    entry.chainDepth = baseEntry.chainDepth + 1u;
    if (entry.chainDepth >= kMaximumStaticDefinitionBaseDepth)
    {
        AddIssue(
            report,
            StaticDefinitionCompositionIssueCode::BaseChainTooDeep,
            id,
            draft.base
        );
        entry.state = ResolveState::Failed;
        return false;
    }

    // The merge itself. Start from the base's already-merged fields, then let
    // every field the child declares replace its entry outright.
    std::map<std::string, MechanismValue> merged = baseEntry.fields;
    for (const auto& field : draft.definition.fields)
    {
        merged[field.first] = field.second;
    }
    entry.fields = std::move(merged);
    entry.state = ResolveState::Done;
    return true;
}

}

bool StaticDefinitionCompositionReport::Success() const noexcept
{
    return issues.empty();
}

bool ComposeStaticDefinitions(
    const std::vector<StaticDefinitionDraft>& drafts,
    std::vector<StaticDefinition>& output,
    StaticDefinitionCompositionReport& report
)
{
    output.clear();
    report = {};

    std::map<StaticDefinitionId, ResolveEntry> entries;
    for (const StaticDefinitionDraft& draft : drafts)
    {
        ResolveEntry entry;
        entry.draft = &draft;
        if (!entries.emplace(draft.definition.id, std::move(entry)).second)
        {
            AddIssue(
                report,
                StaticDefinitionCompositionIssueCode::DuplicateDraft,
                draft.definition.id,
                StaticDefinitionId{}
            );
        }
    }
    if (!report.Success())
    {
        return false;
    }

    // Every draft is resolved, abstract ones included: a template that never
    // ships still has to be well formed, or the error would only surface as a
    // confusing failure in whichever child happened to be resolved first.
    for (auto& entry : entries)
    {
        Resolve(entry.first, entries, report, 0);
    }
    if (!report.Success())
    {
        return false;
    }

    output.reserve(entries.size());
    for (auto& entry : entries)
    {
        if (entry.second.draft->abstractTemplate)
        {
            continue;
        }
        StaticDefinition definition = entry.second.draft->definition;
        definition.fields = std::move(entry.second.fields);
        output.push_back(std::move(definition));
    }
    // `entries` is keyed by StaticDefinitionId, so this is already in id
    // order; sorting states that rather than relying on the container.
    std::sort(
        output.begin(),
        output.end(),
        [](const StaticDefinition& first, const StaticDefinition& second)
        {
            return first.id < second.id;
        }
    );
    return true;
}

}
