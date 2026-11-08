#pragma once

#include "diagnostic.hpp"
#include "frozen_runtime_catalog.hpp"
#include "native_source_layout.hpp"
#include "world_transaction.hpp"
#include "static_definition_registry.hpp"

namespace dillen::authoring {

struct BoundNativeStateSubject
{
    kernel::EntityDefinitionId entityDefinition;
    const parser::NativeStateTimeline* timeline = nullptr;
};

bool BindNativeStateSubject(
    const parser::NativeSourceDocument& document,
    const kernel::FrozenRuntimeCatalog& catalog,
    BoundNativeStateSubject& output,
    parser::DiagnosticBag& diagnostics
);

struct BoundNativeStateWrite
{
    kernel::WorldCommand command;
    parser::SourceSpan sourceSpan;
};

struct NativeStateInput
{
    const parser::NativeSourceDocument* document = nullptr;
    const parser::NativeStateTimeline* timeline = nullptr;
};

bool BindNativeStateInputs(
    const std::vector<NativeStateInput>& documents,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics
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
