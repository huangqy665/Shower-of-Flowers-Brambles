#pragma once

#include <map>
#include <memory>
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
    bool reportUnavailable = false;
    MechanismValue metadata{MechanismValue::Object{}};
    bool admitOnSchedule = false;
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
    const std::map<ContextProgramId, ContextProgramDefinition>& All() const noexcept;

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
    AlgorithmSemanticQuerySubject subject;
    AlgorithmSemanticQueryPredicate precondition;
    std::map<ContextPredicateId, AlgorithmSemanticQueryPredicate> predicates;
    std::vector<CompiledContextEntry> entries;
    AlgorithmSourceSpan sourceSpan;
    std::shared_ptr<const AlgorithmSemanticQueryPredicate> sharedPrecondition;
    MechanismValue metadata{MechanismValue::Object{}};
    bool admitOnSchedule = false;

    const AlgorithmSemanticQueryPredicate& Precondition() const noexcept
    {
        return sharedPrecondition ? *sharedPrecondition : precondition;
    }
};

}
