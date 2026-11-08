#pragma once

#include <memory>
#include <string>
#include <vector>

#include "entity_definition_registry.hpp"
#include "native_state_binding.hpp"

namespace dillen::authoring {

struct NativeAssemblySource
{
    std::string sourceLayer;
    std::shared_ptr<const parser::NativeSourceDocument> document;
};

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
    std::string identity;
    const syntax::Node* source = nullptr;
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
    parser::DiagnosticBag& diagnostics
);

}
