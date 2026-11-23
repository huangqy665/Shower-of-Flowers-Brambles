#include "context_program.hpp"

#include <set>
#include <utility>

namespace dillen::kernel {

ContextProgramRegisterResult ContextProgramRegistry::Register(ContextProgramDefinition definition)
{
    if (frozen_) return ContextProgramRegisterResult::Frozen;
    if (definition.canonicalName.empty() || !definition.id
        || definition.id != StableContextProgramId(definition.canonicalName)
        || definition.entries.empty()) return ContextProgramRegisterResult::Invalid;
    const auto existing = definitions_.find(definition.id);
    if (existing != definitions_.end())
        return existing->second.canonicalName == definition.canonicalName
            ? ContextProgramRegisterResult::Duplicate : ContextProgramRegisterResult::Collision;
    std::set<ContextEntryId> entries;
    std::set<ContextPredicateId> predicates;
    for (const auto& predicate : definition.predicates)
    {
        if (predicate.name.empty() || predicate.name.find("::") != std::string::npos
            || !predicate.id || predicate.id != StableContextPredicateId(definition.id, predicate.name))
            return ContextProgramRegisterResult::Invalid;
        if (!predicates.insert(predicate.id).second) return ContextProgramRegisterResult::Duplicate;
    }
    for (const auto& entry : definition.entries)
    {
        if (entry.name.empty())
        {
            if (entry.id || definition.entries.size() != 1)
                return ContextProgramRegisterResult::Invalid;
        }
        else if (entry.name.find("::") != std::string::npos
            || entry.id != StableContextEntryId(definition.id, entry.name))
            return ContextProgramRegisterResult::Invalid;
        if (!entries.insert(entry.id).second) return ContextProgramRegisterResult::Duplicate;
    }
    definitions_.emplace(definition.id, std::move(definition));
    return ContextProgramRegisterResult::Added;
}

void ContextProgramRegistry::Freeze() { frozen_ = true; }
bool ContextProgramRegistry::IsFrozen() const noexcept { return frozen_; }

const std::map<ContextProgramId, ContextProgramDefinition>& ContextProgramRegistry::All() const noexcept
{
    return definitions_;
}

const ContextProgramDefinition* ContextProgramRegistry::Find(ContextProgramId id) const
{
    const auto found = definitions_.find(id);
    return found == definitions_.end() ? nullptr : &found->second;
}

}
