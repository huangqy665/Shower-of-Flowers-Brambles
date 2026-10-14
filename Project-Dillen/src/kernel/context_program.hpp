#pragma once

#include <map>
#include <string>
#include <vector>

#include "algorithm_semantic_ir.hpp"

namespace dillen::kernel {

struct ContextEntryDefinition
{
    ContextEntryId id;
    std::string name;
    AlgorithmSemanticEffectBlock effects;
};

struct ContextProgramDefinition
{
    ContextProgramId id;
    std::string canonicalName;
    AlgorithmSemanticQuerySubject subject;
    AlgorithmSemanticPredicate precondition;
    std::vector<ContextEntryDefinition> entries;
    struct Predicate
    {
        ContextPredicateId id;
        std::string name;
        AlgorithmSemanticPredicate predicate;
    };
    std::vector<Predicate> predicates;
    AlgorithmSourceSpan sourceSpan;
};

enum class ContextProgramRegisterResult
{
    Added,
    Invalid,
    Duplicate,
    Collision,
    Frozen
};

class ContextProgramRegistry
{
public:
    ContextProgramRegisterResult Register(ContextProgramDefinition definition);
    void Freeze();
    bool IsFrozen() const noexcept;
    const ContextProgramDefinition* Find(ContextProgramId id) const;

private:
    std::map<ContextProgramId, ContextProgramDefinition> definitions_;
    bool frozen_ = false;
};

struct CompiledContextEntry
{
    ContextEntryId id;
    AlgorithmSemanticContextTransaction transaction;
};

struct CompiledContextProgram
{
    ContextProgramId id;
    AlgorithmSemanticQueryPredicate precondition;
    std::map<ContextPredicateId, AlgorithmSemanticQueryPredicate> predicates;
    std::vector<CompiledContextEntry> entries;
    AlgorithmSourceSpan sourceSpan;
};

}
