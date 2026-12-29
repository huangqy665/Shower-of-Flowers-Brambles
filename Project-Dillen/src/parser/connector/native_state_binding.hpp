#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "diagnostic.hpp"
#include "frozen_runtime_catalog.hpp"
#include "native_source_layout.hpp"
#include "world_transaction.hpp"
#include "static_definition_registry.hpp"

namespace dillen::authoring {

struct NativeStateCatalogIndex;

std::shared_ptr<const NativeStateCatalogIndex> PrepareNativeStateCatalogIndex(
    const kernel::FrozenRuntimeCatalog& catalog,
    const std::vector<const parser::NativeStateLayout*>& layouts
);

struct BoundNativeStateSubject
{
    kernel::EntityDefinitionId entityDefinition;
    const parser::NativeStateTimeline* timeline = nullptr;
};

bool BindNativeStateSubject(
    const parser::NativeSourceDocument& document,
    const kernel::FrozenRuntimeCatalog& catalog,
    BoundNativeStateSubject& output,
    parser::DiagnosticBag& diagnostics,
    const NativeStateCatalogIndex* index = nullptr
);

struct BoundNativeStateWrite
{
    kernel::WorldCommand command;
    parser::SourceSpan sourceSpan;
};

struct NativeStateMembers
{
    std::map<std::pair<std::string, std::string>, kernel::MechanismValue::Object> fields;
    kernel::MechanismValue::Object origins;
};

struct NativeStateInput
{
    const parser::NativeSourceDocument* document = nullptr;
    const parser::NativeStateTimeline* timeline = nullptr;
    const NativeStateMembers* members = nullptr;
};

struct NativeStateInvariantSlice;

std::shared_ptr<const NativeStateInvariantSlice> PrepareNativeStateInvariantSlice(
    const std::vector<NativeStateInput>& inputs,
    const kernel::FrozenRuntimeCatalog& catalog,
    const NativeStateCatalogIndex& index,
    const std::set<kernel::EntityTypeId>& assemblyTypes,
    kernel::WorldTransaction& transaction
);

bool CollectNativeStateInputs(
    const std::vector<const parser::NativeSourceDocument*>& documents,
    const kernel::FrozenRuntimeCatalog& catalog,
    const kernel::StaticDefinitionRegistry* definitions,
    std::vector<NativeStateInput>& inputs,
    parser::DiagnosticBag& diagnostics
);

bool BindNativeStateInputs(
    const std::vector<NativeStateInput>& documents,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics,
    const NativeStateCatalogIndex* index = nullptr
);

bool BindPreparedNativeStateInputs(
    const std::vector<NativeStateInput>& documents,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics,
    const NativeStateCatalogIndex* index,
    const NativeStateInvariantSlice* materialized,
    std::size_t& reusedCommands
);

bool BindNativeStateWrites(
    const parser::NativeSourceDocument& document,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics
);

bool BindNativeStateDocuments(
    const std::vector<const parser::NativeSourceDocument*>& documents,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics,
    const kernel::StaticDefinitionRegistry* definitions = nullptr
);

}
