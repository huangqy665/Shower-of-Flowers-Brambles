#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "native_source_layout.hpp"
#include "source_provenance.hpp"
#include "frozen_runtime_catalog.hpp"
#include "static_definition_registry.hpp"
#include "authoritative_world.hpp"

namespace dillen::host {

using StandaloneMemoryProfileSink = std::function<void(const std::string&)>;

void ProfileCatalogMemory(const kernel::FrozenRuntimeCatalog& catalog,
    const kernel::StaticDefinitionRegistry& staticDefinitions,
    const StandaloneMemoryProfileSink& sink);
void ProfileWorldMemory(const world::AuthoritativeWorld& world,
    const kernel::FrozenRuntimeCatalog& catalog, const std::string& phase,
    const StandaloneMemoryProfileSink& sink);

void ProfileNativeSourceMemory(
    const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>& documents,
    const source::SourceMap& sourceMap,
    const StandaloneMemoryProfileSink& sink);

}
