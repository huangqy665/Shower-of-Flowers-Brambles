#include "static_definition_composition.hpp"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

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
    struct Frame
    {
        StaticDefinitionId id;
        std::size_t depth;
        bool entered = false;
    };
    std::vector<Frame> pending{{id, depth, false}};

    const auto fail = [&]() -> bool
    {
        // Match the recursive unwinding contract: ancestors of a failed base
        // are marked Failed, not left indefinitely Active.
        for (const Frame& frame : pending)
            if (auto found = entries.find(frame.id); found != entries.end())
                found->second.state = ResolveState::Failed;
        return false;
    };

    while (!pending.empty())
    {
        Frame& frame = pending.back();
        const auto found = entries.find(frame.id);
        if (found == entries.end()) return fail();
        ResolveEntry& entry = found->second;

        if (!frame.entered)
        {
            if (entry.state == ResolveState::Done)
            {
                pending.pop_back();
                continue;
            }
            if (entry.state == ResolveState::Failed) return fail();
            if (entry.state == ResolveState::Active)
            {
                AddIssue(report, StaticDefinitionCompositionIssueCode::BaseCycle,
                    frame.id, entry.draft->base);
                return fail();
            }
            if (frame.depth >= kMaximumStaticDefinitionBaseDepth)
            {
                AddIssue(report, StaticDefinitionCompositionIssueCode::BaseChainTooDeep,
                    frame.id, entry.draft->base);
                return fail();
            }
            entry.state = ResolveState::Active;
            frame.entered = true;
            const auto& draft = *entry.draft;
            if (!draft.base)
            {
                entry.fields = draft.definition.fields;
                entry.chainDepth = 0;
                entry.state = ResolveState::Done;
                pending.pop_back();
                continue;
            }
            const auto base = entries.find(draft.base);
            if (base == entries.end())
            {
                AddIssue(report, StaticDefinitionCompositionIssueCode::BaseMissing,
                    frame.id, draft.base);
                return fail();
            }
            const auto& baseDefinition = base->second.draft->definition;
            if (baseDefinition.type != draft.definition.type)
            {
                AddIssue(report, StaticDefinitionCompositionIssueCode::BaseTypeMismatch,
                    frame.id, draft.base);
                return fail();
            }
            if (baseDefinition.schemaVersion != draft.definition.schemaVersion)
            {
                AddIssue(report, StaticDefinitionCompositionIssueCode::BaseSchemaVersionMismatch,
                    frame.id, draft.base);
                return fail();
            }
            pending.push_back({draft.base, frame.depth + 1, false});
            continue;
        }

        const auto& draft = *entry.draft;
        const ResolveEntry& base = entries.find(draft.base)->second;
        if (base.state != ResolveState::Done) return fail();
        entry.chainDepth = base.chainDepth + 1u;
        if (entry.chainDepth >= kMaximumStaticDefinitionBaseDepth)
        {
            AddIssue(report, StaticDefinitionCompositionIssueCode::BaseChainTooDeep,
                frame.id, draft.base);
            return fail();
        }
        std::map<std::string, MechanismValue> merged = base.fields;
        for (const auto& field : draft.definition.fields)
            merged[field.first] = field.second;
        entry.fields = std::move(merged);
        entry.state = ResolveState::Done;
        pending.pop_back();
    }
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
