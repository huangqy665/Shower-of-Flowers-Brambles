#pragma once

#include <map>
#include <mutex>

#include "native_assembly_binding.hpp"
#include "product_store.hpp"

namespace dillen::host {

struct RecordReplaySource
{
    std::string subjectType;
    parser::NativeStateLayout::Field field;
    struct Definition
    {
        std::shared_ptr<const kernel::AlgorithmSemanticContextTransaction> transaction;
        std::vector<std::string> diagnostics;
    };
    std::map<std::string, Definition> definitions;
};

struct PreparedRecordEffect
{
    kernel::EntityTypeId type;
    kernel::EntityId subject;
    std::string identity;
    std::shared_ptr<const kernel::AlgorithmSemanticContextTransaction> transaction;
};

using RecordEffectPhases = std::map<std::string, std::vector<PreparedRecordEffect>>;

struct StandaloneSessionContent
{
    std::unique_ptr<const authoring::AuthoringRuntimeData> data;
    source::SourceMap sourceMap;
    std::vector<std::shared_ptr<const parser::NativeSourceDocument>> nativeSources;
    std::vector<authoring::BoundNativeInteraction> boundNativeInteractions;
    std::vector<authoring::InitialWorldProgram> initialWorldPrograms;
};

struct PreparedHistory
{
    struct InvariantHistory
    {
        world::ComponentStore components;
        std::shared_ptr<const authoring::NativeStateInvariantSlice> slice;
        std::size_t commands;
    };
    world::AuthoritativeWorld baseline;
    std::optional<InvariantHistory> invariant;
    std::vector<std::shared_ptr<const parser::NativeSourceDocument>> stateSources;
    std::vector<authoring::NativeStateInput> stateInputs;
    std::shared_ptr<const authoring::NativeStateCatalogIndex> stateIndex;
    bool stateInputsReady = false;
    std::vector<std::string> stateDiagnostics;
    std::vector<authoring::NativeAssemblySelection> assemblies;
    std::vector<RecordReplaySource> replaySources;
};

struct StandaloneSessionPreparation
{
    explicit StandaloneSessionPreparation(const StandaloneSessionConfig& config)
        : products(config), retainInteractionsOnly(config.nativeSourceRetention == NativeSourceRetention::Interactions) {}

    initialization::ProductStore products;
    std::shared_ptr<const StandaloneSessionContent> content;
    std::optional<std::map<std::string, runtime::KernelRuntime::Opening>> openings;
    bool retainInteractionsOnly = false;
    std::vector<std::string> diagnostics;
    mutable std::mutex historyMutex;
    mutable std::shared_ptr<const PreparedHistory> history;
};

struct StandaloneInitializationContinuation
{
    std::size_t nextProgram = 0;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> pausedAt;
    RecordEffectPhases recordEffects;
    std::vector<std::string> priorDiagnostics;
};

bool RestoreContent(StandaloneSessionPreparation& prepared, std::size_t workers);
void StoreContent(const StandaloneSessionPreparation& prepared, const PreparedHistory& history);
void RestoreHistory(const StandaloneSessionPreparation& prepared, PreparedHistory& history);

}
