#include "standalone_session.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

#include "diagnostic.hpp"
#include "file_catalog.hpp"
#include "native_source_layout.hpp"
#include "native_state_binding.hpp"
#include "parser_registry.hpp"
#include "resolver.hpp"
#include "template_registry.hpp"
#include "world_transaction_executor.hpp"

namespace dillen::host {

namespace {

void AppendDiagnostics(
    const parser::DiagnosticBag& diagnostics,
    const parser::ParseWorkspace& workspace,
    std::vector<std::string>& output
)
{
    std::map<parser::SourceId, std::string> paths;
    for (const parser::ParsedFile& file : workspace.files)
    {
        paths.emplace(
            file.source.Id(),
            std::string(file.source.VirtualPath())
        );
    }
    for (const parser::Diagnostic& diagnostic : diagnostics.All())
    {
        const auto path = paths.find(diagnostic.span.begin.source);
        output.push_back(parser::FormatDiagnostic(
            diagnostic,
            path == paths.end() ? std::string_view{} : path->second
        ));
    }
}

void AppendDiagnostics(
    const parser::DiagnosticBag& diagnostics,
    const source::SourceMap& sourceMap,
    std::vector<std::string>& output
)
{
    for (const parser::Diagnostic& diagnostic : diagnostics.All())
    {
        const auto* document = sourceMap.FindDocument(diagnostic.span.begin.source);
        output.push_back(parser::FormatDiagnostic(
            diagnostic,
            document ? std::string_view(document->canonicalPath) : std::string_view{}
        ));
    }
}

bool ValidRulesetSelection(
    const authoring::SelectedRulesetVersion& selection
)
{
    return selection.id
        && !selection.canonicalName.empty()
        && selection.version != 0;
}

}

StandaloneSessionReport::operator bool() const noexcept
{
    return status == StandaloneSessionStatus::Ready;
}

bool StandaloneSession::Start(
    const StandaloneSessionConfig& config,
    StandaloneSessionReport& report
)
{
    Reset();
    report = {};
    const auto progress = [&](const std::string& phase) {
        if (config.progress) config.progress(phase);
    };
    progress("source_layouts");
    std::vector<StandaloneSourceLayerConfig> sources = config.sources;
    if (sources.empty() && !config.contentRoot.empty())
    {
        sources.push_back({
            config.sourceLayerName,
            config.contentRoot,
            config.sourcePriority,
            {},
            {},
            {}
        });
    }
    if (sources.empty() || !ValidRulesetSelection(config.rulesets.root))
    {
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message =
            "at least one Source Layer and a Root Ruleset are required";
        return false;
    }
    if (config.nativeStateDate
        && !parser::IsValidNativeStateDate(*config.nativeStateDate))
    {
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message = "native state date must have positive components";
        return false;
    }
    std::set<std::string> sourceNames;
    for (const StandaloneSourceLayerConfig& source : sources)
    {
        std::error_code pathError;
        if (source.name.empty()
            || source.root.empty()
            || !sourceNames.emplace(source.name).second
            || !std::filesystem::is_directory(source.root, pathError)
            || pathError)
        {
            report.status = StandaloneSessionStatus::InvalidConfiguration;
            report.message = "Source Layers must be unique directories";
            return false;
        }
    }
    for (const authoring::SelectedRulesetVersion& extension
        : config.rulesets.extensions)
    {
        if (!ValidRulesetSelection(extension))
        {
            report.status = StandaloneSessionStatus::InvalidConfiguration;
            report.message = "every Ruleset extension must be versioned";
            return false;
        }
    }

    auto authoringSession = std::make_unique<authoring::AuthoringSession>(
        config.rulesets
    );
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::Resolver resolver;
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    if (!authoringSession->Register(templates, parsers, resolver)
        || !parser::RegisterSourceLayoutFrontend(templates, parsers)
        || !parser::RegisterSourceLayoutFrontend(
            layoutTemplates, layoutParsers))
    {
        report.status =
            StandaloneSessionStatus::FrontendRegistrationFailed;
        report.message = "Dillen Authoring frontend registration failed";
        Reset();
        return false;
    }
    layoutTemplates.Freeze();
    layoutParsers.Freeze();
    parser::DiagnosticBag layoutDiagnostics;
    parser::FileCatalogSnapshotOptions snapshotOptions;
    snapshotOptions.collectStats = static_cast<bool>(config.memoryProfile);
    auto fileSnapshot = std::make_shared<parser::FileCatalogSnapshot>(snapshotOptions);
    parser::FileCatalog layoutCatalog({}, fileSnapshot);
    parser::FileCatalog fileCatalog({}, fileSnapshot);
    parser::SourceLayerId sourceId = 1;
    for (const StandaloneSourceLayerConfig& source : sources)
    {
        parser::SourceLayer layer;
        layer.id = sourceId++;
        layer.name = source.name;
        layer.root = source.root;
        layer.priority = source.priority;
        layer.replacePaths = source.replacePaths;
        layer.virtualPrefix = source.virtualPrefix;
        layer.includePatterns = source.includePatterns;
        parser::SourceLayer layoutLayer = layer;
        if (layoutLayer.includePatterns.empty()) layoutLayer.includePatterns = {"**/*.dsource"};
        if (!layoutCatalog.AddLayer(std::move(layoutLayer))
            || !fileCatalog.AddLayer(std::move(layer)))
        {
            report.status = StandaloneSessionStatus::CatalogBuildFailed;
            report.message = "Source Layer registration failed";
            Reset();
            return false;
        }
    }
    parser::ParseWorkspace layoutWorkspace;
    if (!layoutCatalog.Build(layoutTemplates, layoutDiagnostics)
        || !layoutCatalog.Parse(
            layoutParsers, layoutWorkspace, layoutDiagnostics))
    {
        AppendDiagnostics(
            layoutDiagnostics, layoutWorkspace, report.diagnostics
        );
        report.status = StandaloneSessionStatus::CatalogBuildFailed;
        report.message = "source layout discovery failed";
        Reset();
        return false;
    }
    std::vector<parser::NativeSourceBinding> nativeBindings;
    // Bindings whose documents carry interactions; under the Interactions
    // policy these are the documents the session keeps.
    std::set<std::string> interactionBindings;
    for (const parser::ParsedFile& file : layoutWorkspace.files)
    {
        const auto* bindings = file.result.artifact.As<
            std::vector<parser::NativeSourceBinding>>();
        if (bindings == nullptr)
        {
            AppendDiagnostics(
                layoutDiagnostics, layoutWorkspace, report.diagnostics
            );
            report.status = StandaloneSessionStatus::FrontendRegistrationFailed;
            report.message = "source layout registration failed";
            Reset();
            return false;
        }
        for (const auto& binding : *bindings)
            if (!binding.interactions.empty()) interactionBindings.insert(binding.name);
        nativeBindings.insert(nativeBindings.end(), bindings->begin(), bindings->end());
    }
    if (!parser::RegisterNativeSourceBindings(nativeBindings, templates, parsers, layoutDiagnostics))
    {
        AppendDiagnostics(layoutDiagnostics, layoutWorkspace, report.diagnostics);
        report.status = StandaloneSessionStatus::FrontendRegistrationFailed;
        report.message = "source layout registration failed";
        Reset();
        return false;
    }
    nativeBindings = std::vector<parser::NativeSourceBinding>{};
    layoutWorkspace = parser::ParseWorkspace{};
    layoutCatalog = parser::FileCatalog{};
    layoutParsers = parser::ParserRegistry{};
    layoutTemplates = parser::TemplateRegistry{};
    layoutDiagnostics = parser::DiagnosticBag{};
    templates.Freeze();
    parsers.Freeze();
    resolver.Freeze();

    parser::DiagnosticBag diagnostics;
    if (!fileCatalog.Build(templates, diagnostics))
    {
        parser::ParseWorkspace emptyWorkspace;
        AppendDiagnostics(diagnostics, emptyWorkspace, report.diagnostics);
        report.status = StandaloneSessionStatus::CatalogBuildFailed;
        report.message = "Authoring source catalog failed";
        Reset();
        return false;
    }

    parser::ParseWorkspace workspace;
    progress("parse_content");
    if (!fileCatalog.Parse(parsers, workspace, diagnostics))
    {
        AppendDiagnostics(diagnostics, workspace, report.diagnostics);
        report.status = StandaloneSessionStatus::ParseFailed;
        report.message = "Authoring source parsing failed";
        Reset();
        return false;
    }
    parsers = parser::ParserRegistry{};
    templates = parser::TemplateRegistry{};
    fileCatalog = parser::FileCatalog{};
    if (config.memoryProfile)
    {
        const auto stats = fileSnapshot->Stats();
        config.memoryProfile("owner=file_snapshot files_read=" + std::to_string(stats.filesRead)
            + " bytes_read=" + std::to_string(stats.bytesRead)
            + " files_reused=" + std::to_string(stats.filesReused)
            + " bytes_reused=" + std::to_string(stats.bytesReused)
            + " directories_enumerated=" + std::to_string(stats.directoriesEnumerated)
            + " directories_reused=" + std::to_string(stats.directoriesReused)
            + " cached_bytes=" + std::to_string(stats.cachedBytes)
            + " peak_cached_bytes=" + std::to_string(stats.peakCachedBytes)
            + " directory_bytes=" + std::to_string(stats.directoryBytes));
    }
    fileSnapshot.reset();
    std::size_t releasedTokenBytes = 0;
    std::size_t releasedTokenDocuments = 0;
    for (const auto& file : workspace.files)
    {
        const auto* document = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        if (!file.result.success || !document || !*document || !(*document)->structured) continue;
        auto& tokens = (*document)->syntax.tokens;
        releasedTokenBytes += tokens.capacity() * sizeof(syntax::Token);
        ++releasedTokenDocuments;
        tokens = std::vector<syntax::Token>{};
    }
    progress("native_tokens_released: documents=" + std::to_string(releasedTokenDocuments)
        + " capacity_bytes=" + std::to_string(releasedTokenBytes));
    progress("resolve_and_freeze");
    if (!resolver.Resolve(workspace, diagnostics)
        || diagnostics.HasErrors())
    {
        AppendDiagnostics(diagnostics, workspace, report.diagnostics);
        report.status = StandaloneSessionStatus::ResolveFailed;
        report.message = "Authoring resolution or compile failed";
        Reset();
        return false;
    }
    AppendDiagnostics(diagnostics, workspace, report.diagnostics);
    diagnostics = parser::DiagnosticBag{};
    resolver = parser::Resolver{};

    const auto compileStatistics = authoringSession->CompileReport().statistics;
    progress("compile_complete: semantic_builds=" + std::to_string(compileStatistics.semanticBuildCount)
        + " semantic_resolves=" + std::to_string(compileStatistics.semanticResolveCount)
        + " legacy_lowers=" + std::to_string(compileStatistics.legacyLowerCount)
        + " definition_reuses=" + std::to_string(compileStatistics.programReuseCount)
        + " dependency_algorithm_scans=" + std::to_string(compileStatistics.dependencyAlgorithmScans)
        + " dependency_context_scans=" + std::to_string(compileStatistics.dependencyContextScans));

    if (config.requireNativeSemanticBinding)
    {
        parser::DiagnosticBag nativeDiagnostics;
        const auto bindingCache = authoring::CreateNativeSemanticBindingCache();
        const auto resolutionCache = kernel::CreateAlgorithmSemanticResolutionCache();
        bool nativeBound = true;
        authoring::NativeAssemblyBindingContext assemblies;
        assemblies.catalog = &authoringSession->RuntimeCatalog();
        for (const auto& file : workspace.files)
        {
            if (!file.result.success || file.catalog.disposition != parser::CatalogDisposition::Active) continue;
            const auto* document = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
            if (document && *document && (*document)->assemblyLayout) assemblies.sources.push_back(document->get());
        }
        for (const parser::ParsedFile& file : workspace.files)
        {
            const auto* document = file.result.artifact.As<
                std::shared_ptr<parser::NativeSourceDocument>>();
            if (document == nullptr || !*document) continue;
            std::vector<authoring::BoundNativeInteraction> bound;
            if (authoring::BindNativeSourceDocument(
                    **document, bound, nativeDiagnostics, &authoringSession->StaticDefinitions(), &assemblies, bindingCache.get())
                && authoring::ResolveNativeInteractionPredicates(
                    bound, authoringSession->RuntimeCatalog(), nativeDiagnostics)
                && authoring::ResolveNativeInteractionEffects(
                    bound, authoringSession->RuntimeCatalog(), nativeDiagnostics, resolutionCache.get()))
            {
                boundNativeInteractions_.insert(
                    boundNativeInteractions_.end(),
                    std::make_move_iterator(bound.begin()),
                    std::make_move_iterator(bound.end())
                );
            }
            else
            {
                nativeBound = false;
            }
        }
        AppendDiagnostics(
            nativeDiagnostics, workspace, report.diagnostics
        );
        if (!nativeBound || nativeDiagnostics.HasErrors())
        {
            report.status = StandaloneSessionStatus::NativeSemanticBindFailed;
            report.message = "native interaction semantic binding failed";
            Reset();
            return false;
        }
    }

    const bool retainInteractionsOnly =
        config.nativeSourceRetention == NativeSourceRetention::Interactions;
    for (const parser::ParsedFile& file : workspace.files)
    {
        const auto* document = file.result.artifact.As<
            std::shared_ptr<parser::NativeSourceDocument>>();
        if (document == nullptr) continue;
        // Every cache keyed by syntax-node address is gone by now (the
        // strict binding cache above, the AuthoringSession's below is only
        // destroyed, never consulted again), so detaching the table cannot
        // leave a stale key. The tables -- and through them the operator
        // library syntax -- are freed with the AuthoringSession.
        if (retainInteractionsOnly && *document) (*document)->SetOperators({});
        nativeSources_.push_back(*document);
    }
    authoringSourceMap_ = std::move(workspace.sourceMap);
    progress("release_parse_workspace");
    workspace = parser::ParseWorkspace{};
    progress("parse_workspace_released");

    const auto initialWorldPrograms = authoringSession->InitialWorldPrograms();
    auto nativeAssemblies = authoringSession->ReleaseNativeAssemblies();
    progress("release_build_data");
    runtimeData_ = authoringSession->ReleaseRuntimeData();
    authoringSession.reset();
    progress("build_data_released");
    // Documents released in two steps: compile-only ones now, state
    // documents once history is bound. A document kept for interactions is
    // never released, so raw syntax pointers held by interaction consumers
    // (BoundNativeInteractions, panels) stay valid.
    const auto releaseDocuments = [&](bool keepState, const char* stage)
    {
        if (!retainInteractionsOnly) return;
        const auto before = nativeSources_.size();
        nativeSources_.erase(std::remove_if(nativeSources_.begin(), nativeSources_.end(),
            [&](const std::shared_ptr<const parser::NativeSourceDocument>& document) {
                if (!document) return true;
                if (interactionBindings.count(document->bindingName) != 0) return false;
                return !(keepState && document->stateLayout);
            }), nativeSources_.end());
        nativeSources_.shrink_to_fit();
        progress(std::string("native_sources_released: stage=") + stage
            + " retained=" + std::to_string(nativeSources_.size())
            + " released=" + std::to_string(before - nativeSources_.size()));
    };
    releaseDocuments(true, "compile");
    ProfileNativeSourceMemory(nativeSources_, authoringSourceMap_, config.memoryProfile);
    ProfileCatalogMemory(runtimeData_->catalog, runtimeData_->staticDefinitions, config.memoryProfile);

    world::InitialWorldBuildReport worldReport;
    progress("build_world");
    if (!world::InitialWorldBuilder{}.Build(
            runtimeData_->catalog,
            world_,
            worldReport))
    {
        report.status = StandaloneSessionStatus::WorldBuildFailed;
        report.message = "initial Authoritative World construction failed";
        report.worldIssues = std::move(worldReport.issues);
        Reset();
        return false;
    }
    progress("world_built");
    ProfileWorldMemory(world_, runtimeData_->catalog, "world_built", config.memoryProfile);
    if (config.nativeStateDate)
    {
        progress("initialize_history");
        parser::DiagnosticBag stateDiagnostics;
        std::vector<authoring::BoundNativeStateWrite> writes;
        std::vector<const parser::NativeSourceDocument*> stateDocuments;
        for (const auto& document : nativeSources_)
        {
            if (!document || !document->stateLayout) continue;
            stateDocuments.push_back(document.get());
        }
        bool stateBound = authoring::BindNativeStateDocuments(
            stateDocuments, runtimeData_->catalog,
            *config.nativeStateDate, writes, stateDiagnostics, &runtimeData_->staticDefinitions
        );
        if (stateBound)
        {
            stateBound = authoring::AppendNativeAssemblyWrites(nativeAssemblies,
                runtimeData_->catalog, *config.nativeStateDate, writes, stateDiagnostics);
        }
        AppendDiagnostics(stateDiagnostics, authoringSourceMap_, report.diagnostics);
        if (!stateBound || stateDiagnostics.HasErrors())
        {
            report.status = StandaloneSessionStatus::NativeStateBindFailed;
            report.message = "native state binding failed";
            Reset();
            return false;
        }
        if (!writes.empty())
        {
            progress("history_bound: writes=" + std::to_string(writes.size()));
            kernel::WorldTransaction transaction;
            transaction.commands.reserve(writes.size());
            for (authoring::BoundNativeStateWrite& write : writes)
            {
                transaction.commands.push_back(std::move(write.command));
            }
            const world::StagedWorldTransactionResult applied =
                world::WorldTransactionExecutor{}.ApplyStaged(
                    world_, transaction, runtimeData_->catalog, 0
                );
            if (!applied)
            {
                if (applied.commandIndex < writes.size())
                {
                    stateDiagnostics.Error(
                        "native_state.transaction_rejected",
                        "native state write was rejected by the world",
                        writes[applied.commandIndex].sourceSpan
                    );
                    AppendDiagnostics(
                        stateDiagnostics, authoringSourceMap_, report.diagnostics
                    );
                }
                report.status = StandaloneSessionStatus::NativeStateApplyFailed;
                report.message = "native state transaction failed";
                Reset();
                return false;
            }
            progress("history_applied: recorded_changes=0");
        }
    }
    nativeAssemblies = std::vector<authoring::NativeAssemblySelection>{};
    progress("history_temporaries_released");
    releaseDocuments(false, "history");
    ProfileWorldMemory(world_, runtimeData_->catalog, "history_loaded", config.memoryProfile);
    runtime_ = std::make_unique<runtime::KernelRuntime>(
        world_,
        runtimeData_->catalog,
        config.eventRetention
    );
    if (!initialWorldPrograms.empty() && !config.nativeStateDate)
    {
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message = "initial world programs require an explicit native state date";
        Reset();
        return false;
    }
    if (config.worldClock && !InitializeWorldClock(*runtime_, *config.worldClock, report.message))
    {
        report.status = StandaloneSessionStatus::ClockInitializationFailed;
        Reset();
        return false;
    }
    for (const auto& initializer : initialWorldPrograms)
    {
        if (initializer.programName == config.memoryProfileProgram)
            ProfileWorldMemory(world_, runtimeData_->catalog, "before_initializer:" + initializer.programName, config.memoryProfile);
        progress("initialize_program: " + initializer.programName);
        const auto started = std::chrono::steady_clock::now();
        std::uint64_t peakInstructions = 0;
        std::size_t peakCommands = 0;
        const auto type = kernel::StableEntityTypeId(initializer.entityTypeName);
        const auto subjects = world_.Entities().FindByType(type);
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = initializer.instructionBudget;
        for (const auto subject : subjects)
        {
            runtime::SemanticEffectArguments arguments;
            arguments.subject = runtime::SemanticScopeSubject{
                kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, subject.value, {}};
            const auto result = runtime_->ApplyContextProgram(kernel::StableContextProgramId(initializer.programName),
                std::nullopt, arguments, 0, policy);
            peakInstructions = std::max(peakInstructions, result.budget.instructionsConsumed);
            peakCommands = std::max(peakCommands, result.effects.commands.size());
            if (!result)
            {
                parser::DiagnosticBag initializerDiagnostics;
                initializerDiagnostics.Error("native_state.initial_world_program_failed",
                    "initial world program failed for Entity " + std::to_string(subject.value) + ": " + initializer.programName
                        + "; " + (result.effects.message.empty() ? result.precondition.message : result.effects.message)
                        + "; instructions=" + std::to_string(result.budget.instructionsConsumed)
                        + "; commands=" + std::to_string(result.effects.commands.size()),
                    initializer.sourceSpan);
                AppendDiagnostics(initializerDiagnostics, authoringSourceMap_, report.diagnostics);
                report.status = StandaloneSessionStatus::InitialWorldProgramFailed;
                report.message = "initial world program failed; staged session discarded";
                Reset();
                return false;
            }
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
        progress("initialize_program_complete: " + initializer.programName
            + " subjects=" + std::to_string(subjects.size())
            + " peak_instructions=" + std::to_string(peakInstructions)
            + " peak_commands=" + std::to_string(peakCommands)
            + " retained_facts=" + std::to_string(runtime_->Events().Size())
            + " pending_algorithm_events=" + std::to_string(runtime_->PendingAlgorithmEventCount())
            + " elapsed_ms=" + std::to_string(elapsed));
        if (initializer.programName == config.memoryProfileProgram)
            ProfileWorldMemory(world_, runtimeData_->catalog, "after_initializer:" + initializer.programName, config.memoryProfile);
    }
    report.status = StandaloneSessionStatus::Ready;
    report.message = "Standalone Dillen session is ready";
    return true;
}

void StandaloneSession::Reset()
{
    // Consumers before holders: bound interactions point into documents.
    runtime_.reset();
    boundNativeInteractions_.clear();
    nativeSources_.clear();
    authoringSourceMap_ = {};
    world_ = {};
    runtimeData_.reset();
}

bool StandaloneSession::IsReady() const noexcept
{
    return runtime_ != nullptr && runtimeData_ != nullptr;
}

const kernel::FrozenRuntimeCatalog& StandaloneSession::Catalog() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return runtimeData_->catalog;
}

const kernel::StaticDefinitionRegistry& StandaloneSession::StaticDefinitions() const
{
    if (!IsReady()) throw std::logic_error("Standalone session is not ready");
    return runtimeData_->staticDefinitions;
}

const std::vector<presentation_contract::PresentationAsset>&
StandaloneSession::PresentationAssets() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return runtimeData_->presentationAssets;
}

presentation_contract::PresentationFingerprint
StandaloneSession::PresentationFingerprint() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return runtimeData_->presentationFingerprint;
}

const world::AuthoritativeWorld& StandaloneSession::World() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return world_;
}

const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>&
StandaloneSession::NativeSources() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return nativeSources_;
}

const std::vector<authoring::BoundNativeInteraction>&
StandaloneSession::BoundNativeInteractions() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return boundNativeInteractions_;
}

const source::SourceMap& StandaloneSession::AuthoringSourceMap() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return authoringSourceMap_;
}

runtime::KernelRuntime& StandaloneSession::Runtime()
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return *runtime_;
}

const runtime::KernelRuntime& StandaloneSession::Runtime() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return *runtime_;
}

}
