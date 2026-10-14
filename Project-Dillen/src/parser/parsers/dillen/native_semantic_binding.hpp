#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "algorithm_semantic_ir.hpp"
#include "context_program.hpp"
#include "native_source_layout.hpp"

namespace dillen::authoring {

struct BoundNativeField
{
    parser::NativeInteractionFieldRole role =
        parser::NativeInteractionFieldRole::Data;
    const syntax::Entry* source = nullptr;
    std::string identity;
    std::optional<kernel::AlgorithmSemanticPredicate> predicate;
    std::optional<kernel::AlgorithmSemanticQueryPredicate> resolvedPredicate;
    std::optional<kernel::AlgorithmSemanticEffectBlock> effect;
    std::optional<kernel::AlgorithmSemanticContextEffects> resolvedEffect;
};

struct BoundNativeInteraction
{
    std::string identity;
    std::string identityNamespace;
    const syntax::Entry* source = nullptr;
    std::optional<kernel::AlgorithmSemanticQuerySubject> subject;
    std::vector<BoundNativeField> fields;
    std::optional<std::size_t> commitPredicateIndex;
    std::optional<kernel::AlgorithmSemanticPredicate> unguardedInvocation;
};

bool BindNativeSourceDocument(
    const parser::NativeSourceDocument& document,
    std::vector<BoundNativeInteraction>& output,
    parser::DiagnosticBag& diagnostics
);

bool BuildNativeContextProgram(
    const BoundNativeInteraction& interaction,
    kernel::ContextProgramDefinition& output,
    parser::DiagnosticBag& diagnostics
);

bool ResolveNativeInteractionPredicates(
    std::vector<BoundNativeInteraction>& interactions,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::DiagnosticBag& diagnostics
);

bool ResolveNativeInteractionEffects(
    std::vector<BoundNativeInteraction>& interactions,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::DiagnosticBag& diagnostics
);

bool ResolveNativeInteractionEffectSequence(
    const BoundNativeInteraction& interaction,
    std::optional<std::string_view> selectedChoice,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::AlgorithmSemanticContextEffects& output,
    parser::DiagnosticBag& diagnostics
);

bool ResolveNativeInteractionTransaction(
    const BoundNativeInteraction& interaction,
    std::optional<std::string_view> selectedChoice,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::AlgorithmSemanticContextTransaction& output,
    parser::DiagnosticBag& diagnostics
);

}
