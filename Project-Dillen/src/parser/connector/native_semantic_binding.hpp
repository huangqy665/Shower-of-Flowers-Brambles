#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "algorithm_semantic_ir.hpp"
#include "context_program.hpp"
#include "native_source_layout.hpp"
#include "static_definition_registry.hpp"

namespace dillen::authoring {

struct NativeAssemblyBindingContext;
struct AlgorithmDescriptorDocument;
class NativeSemanticBindingCache;

std::shared_ptr<NativeSemanticBindingCache> CreateNativeSemanticBindingCache();

struct NativeCommandContext
{
    kernel::AlgorithmSemanticQuerySubject subject;
    kernel::AlgorithmSemanticPredicate precondition;
};

struct NativeEffectCommand
{
    std::shared_ptr<const NativeCommandContext> context;
    std::shared_ptr<const kernel::AlgorithmSemanticEffectTemplate> effect;
};

std::shared_ptr<const kernel::AlgorithmSemanticEffectTemplate> BindNativeCommandTemplate(
    const parser::NativeSourceBinding& library, const std::string& operation,
    parser::DiagnosticBag& diagnostics, NativeSemanticBindingCache& cache);

bool ResolveNativeEffectCommand(
    const NativeEffectCommand& command, const std::vector<kernel::MechanismValue>& arguments,
    const kernel::FrozenRuntimeCatalog& catalog, kernel::AlgorithmSemanticContextTransaction& output,
    kernel::AlgorithmSemanticBuildReport& report, kernel::AlgorithmSemanticResolutionCache* cache = nullptr);

bool ContainsNativeEffectCalls(
    const syntax::Node& node,
    bool& containsCall,
    parser::DiagnosticBag& diagnostics
);

bool BindAlgorithmNativeEffects(
    AlgorithmDescriptorDocument& document,
    std::shared_ptr<const parser::NativeOperatorLibraries> libraries,
    parser::DiagnosticBag& diagnostics,
    NativeSemanticBindingCache* cache = nullptr
);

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
    std::vector<std::size_t> commitPredicateIndices;
    bool admitOnSchedule = false;
    std::optional<kernel::AlgorithmSemanticPredicate> unguardedInvocation;
    kernel::MechanismValue metadata{kernel::MechanismValue::Object{}};
};

bool BindNativeSourceDocument(
    const parser::NativeSourceDocument& document,
    std::vector<BoundNativeInteraction>& output,
    parser::DiagnosticBag& diagnostics,
    const kernel::StaticDefinitionRegistry* definitions = nullptr,
    const NativeAssemblyBindingContext* assemblies = nullptr,
    NativeSemanticBindingCache* cache = nullptr,
    const parser::NativeInteraction* single = nullptr
);

bool ResolveHistoryRecordEffect(
    const parser::NativeSourceDocument& document, const syntax::Entry& effect,
    kernel::EntityTypeId subjectType, const kernel::FrozenRuntimeCatalog& catalog,
    const kernel::StaticDefinitionRegistry& definitions, NativeSemanticBindingCache& cache,
    kernel::AlgorithmSemanticContextTransaction& output, parser::DiagnosticBag& diagnostics);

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
    parser::DiagnosticBag& diagnostics,
    kernel::AlgorithmSemanticResolutionCache* cache = nullptr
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
