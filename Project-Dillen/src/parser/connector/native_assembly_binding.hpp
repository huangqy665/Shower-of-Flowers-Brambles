#pragma once

#include <memory>
#include <string>
#include <vector>

#include "entity_definition_registry.hpp"
#include "native_state_binding.hpp"
#include "algorithm_semantic_ir.hpp"

namespace dillen::authoring {

struct NativeAssemblySource
{
    std::string sourceLayer;
    std::shared_ptr<const parser::NativeSourceDocument> document;
};

struct NativeAssemblyBindingContext
{
    std::vector<const parser::NativeSourceDocument*> sources;
    const kernel::ComponentSchemaRegistry* schemas = nullptr;
    const kernel::FrozenRuntimeCatalog* catalog = nullptr;
};

bool BindNativeAssemblyEffect(
    const syntax::Entry& entry,
    const parser::NativeOperatorDeclaration& declaration,
    const NativeAssemblyBindingContext& context,
    const kernel::StaticDefinitionRegistry& definitions,
    kernel::AlgorithmSemanticEffectBlock& output,
    bool& skipped,
    parser::DiagnosticBag& diagnostics
);

struct NativeAssemblyDeclaration
{
    std::string sourceLayer;
    std::string bindingName;
    parser::NativeAssemblyLayout layout;
};

struct NativeAssemblyNode
{
    kernel::EntityDefinitionId definition;
    kernel::EntityDefinitionId parent;
    const syntax::Node* source = nullptr;
    parser::NativeStateTimeline timeline;
};

struct NativeAssemblyCandidate
{
    std::shared_ptr<const parser::NativeSourceDocument> document;
    std::vector<NativeAssemblyNode> nodes;
};

struct NativeAssemblySelection
{
    std::shared_ptr<const parser::NativeSourceDocument> selector;
    parser::NativeAssemblyLayout layout;
    std::map<std::string, NativeAssemblyCandidate> candidates;
};

bool DeclareNativeAssemblies(
    const std::vector<NativeAssemblySource>& sources,
    const std::vector<NativeAssemblyDeclaration>& declarations,
    const kernel::ComponentSchemaRegistry& schemas,
    kernel::EntityDefinitionRegistry& entities,
    std::vector<NativeAssemblySelection>& output,
    parser::DiagnosticBag& diagnostics
);

bool AppendNativeAssemblyWrites(
    const std::vector<NativeAssemblySelection>& selections,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics,
    const NativeStateCatalogIndex* index = nullptr
);

}
