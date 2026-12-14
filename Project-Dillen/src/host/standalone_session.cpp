#include "standalone_session.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <iterator>
#include <map>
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
            file.source->Id(),
            std::string(file.source->VirtualPath())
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

void CompileRecordEffects(RecordReplaySource& source,
    const std::vector<std::shared_ptr<parser::NativeSourceDocument>>& documents,
    const authoring::AuthoringRuntimeData& data)
{
    const auto& replay = *source.field.replay;
    const auto type = kernel::StableEntityTypeId(source.subjectType);
    const auto cache = authoring::CreateNativeSemanticBindingCache();
    for (const auto& group : replay.groups)
    for (const auto& document : documents)
    {
        if (!document->structured || document->contentType != replay.contentType) continue;
        for (const auto& section : document->syntax.root.entries)
        {
            if (!section.key || section.key->text != group || !section.value || section.value->kind != syntax::NodeKind::Block) continue;
            for (const auto& item : section.value->entries)
            {
                if (!item.key || !item.value || item.value->kind != syntax::NodeKind::Block) continue;
                const std::string name(item.key->text);
                auto [definition, inserted] = source.definitions.try_emplace(name);
                if (!inserted) continue;
                auto& result = definition->second;
                const syntax::Entry* effect = nullptr;
                for (const auto& child : item.value->entries)
                {
                    if (!child.key || child.key->text != replay.effect) continue;
                    if (effect) { effect = nullptr; break; }
                    effect = &child;
                }
                const std::string location = std::string(document->source->VirtualPath()) + ":" + std::to_string(item.span.begin.line);
                if (!effect)
                {
                    result.diagnostics.push_back("history replay skipped " + name + " at " + location + ": expected one " + replay.effect);
                    continue;
                }
                parser::DiagnosticBag diagnostics;
                auto transaction = std::make_shared<kernel::AlgorithmSemanticContextTransaction>();
                if (authoring::ResolveHistoryRecordEffect(*document, *effect, type, data.catalog, data.staticDefinitions,
                        *cache, *transaction, diagnostics))
                    result.transaction = std::move(transaction);
                else
                {
                    std::set<std::string> seen;
                    for (const auto& issue : diagnostics.All())
                        if (seen.insert(issue.message).second)
                            result.diagnostics.push_back("history replay skipped " + name + " at " + location + ": " + issue.message);
                }
            }
        }
    }
}

void SelectRecordEffects(const RecordReplaySource& source,
    const world::AuthoritativeWorld& world, const authoring::AuthoringRuntimeData& data,
    RecordEffectPhases& phases, std::vector<std::string>& messages)
{
    const auto& field = source.field;
    const auto& replay = *field.replay;
    const auto type = kernel::StableEntityTypeId(source.subjectType);
    const auto component = kernel::StableComponentTypeId(field.componentName);
    const auto* layout = data.catalog.FindComponentLayout(component);
    if (!layout) return;
    const auto slot = layout->fieldSlotsByName.find(field.targetName);
    if (slot == layout->fieldSlotsByName.end()) return;
    std::set<std::string> reported;
    for (const auto subject : world.Entities().FindByType(type))
    {
        const auto* record = world.Components().Find(subject, component);
        if (!record || slot->second.value >= record->values.size()) continue;
        const auto* list = std::get_if<kernel::MechanismValue::List>(&record->values[slot->second.value].data);
        if (!list) continue;
        for (const auto& entry : *list)
        {
            const auto* members = std::get_if<kernel::MechanismValue::Object>(&entry.data);
            if (!members || !members->count(field.recordValueMember)) continue;
            const auto* name = std::get_if<std::string>(&members->at(field.recordValueMember).data);
            if (!name) continue;
            const auto found = source.definitions.find(*name);
            if (found != source.definitions.end() && found->second.transaction)
                phases[replay.after].push_back({type, subject, *name, found->second.transaction});
            else if (reported.insert(*name).second)
            {
                if (found == source.definitions.end())
                    messages.push_back("history replay skipped " + *name + ": no definition in the selected structured " + replay.contentType + " sources");
                else messages.insert(messages.end(), found->second.diagnostics.begin(), found->second.diagnostics.end());
            }
        }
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

// The configured count, else DILLEN_WORKER_THREADS, else the hardware's. The
// variable exists so the same binary can be run with 1 and N threads and the
// results compared byte for byte.
std::size_t ConfiguredWorkerThreads(std::size_t requested)
{
    if (requested != 0) return std::min<std::size_t>(requested, 256);
    std::string text;
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "DILLEN_WORKER_THREADS") == 0 && value)
    {
        text = value;
        std::free(value);
    }
#else
    if (const char* value = std::getenv("DILLEN_WORKER_THREADS")) text = value;
#endif
    std::size_t parsed = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (!text.empty() && error == std::errc{} && end == text.data() + text.size() && parsed > 0)
        return std::min<std::size_t>(parsed, 256);
    return kernel::WorkerPool::DefaultThreads();
}

}

StandaloneSessionReport::operator bool() const noexcept
{
    return status == StandaloneSessionStatus::Ready;
}

struct StandaloneSessionContent
{
    std::unique_ptr<const authoring::AuthoringRuntimeData> data;
    source::SourceMap sourceMap;
    std::vector<std::shared_ptr<const parser::NativeSourceDocument>> nativeSources;
    std::vector<authoring::BoundNativeInteraction> boundNativeInteractions;
    std::vector<authoring::InitialWorldProgram> initialWorldPrograms;
};

struct StandaloneSessionPreparation
{
    struct InvariantHistory
    {
        world::ComponentStore components;
        std::shared_ptr<const authoring::NativeStateInvariantSlice> slice;
        std::size_t commands;
    };
    std::shared_ptr<const StandaloneSessionContent> content;
    world::AuthoritativeWorld baseline;
    std::optional<InvariantHistory> invariant;
    std::vector<std::shared_ptr<const parser::NativeSourceDocument>> stateSources;
    std::vector<authoring::NativeStateInput> stateInputs;
    std::shared_ptr<const authoring::NativeStateCatalogIndex> stateIndex;
    bool stateInputsReady = false;
    bool retainInteractionsOnly = false;
    std::vector<std::string> stateDiagnostics;
    std::vector<authoring::NativeAssemblySelection> assemblies;
    std::vector<RecordReplaySource> replaySources;
    std::vector<std::string> diagnostics;
};

struct StandaloneInitializationContinuation
{
    std::size_t nextProgram = 0;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> pausedAt;
    RecordEffectPhases recordEffects;
    std::vector<std::string> priorDiagnostics;
};

const std::vector<presentation_contract::PresentationAsset>&
StandaloneSession::PreparedPresentationAssets(const Prepared& prepared)
{
    if (!prepared) throw std::logic_error("Standalone session is not prepared");
    return prepared->content->data->presentationAssets;
}

StandaloneSession::StandaloneSession() = default;
StandaloneSession::~StandaloneSession() = default;

StandaloneSession::Prepared StandaloneSession::Prepare(const StandaloneSessionConfig& config, StandaloneSessionReport& report)
{
    report = {};
    auto prepared = std::make_shared<StandaloneSessionPreparation>();
    auto content = std::make_shared<StandaloneSessionContent>();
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
        return {};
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
            return {};
        }
    }
    for (const authoring::SelectedRulesetVersion& extension
        : config.rulesets.extensions)
    {
        if (!ValidRulesetSelection(extension))
        {
            report.status = StandaloneSessionStatus::InvalidConfiguration;
            report.message = "every Ruleset extension must be versioned";
            return {};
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
        return {};
    }
    layoutTemplates.Freeze();
    layoutParsers.Freeze();
    parser::DiagnosticBag layoutDiagnostics;
    parser::FileCatalogSnapshotOptions snapshotOptions;
    snapshotOptions.collectStats = static_cast<bool>(config.memoryProfile);
    auto fileSnapshot = std::make_shared<parser::FileCatalogSnapshot>(snapshotOptions);
    const std::size_t workerThreads = ConfiguredWorkerThreads(config.workerThreads);
    kernel::WorkerPool workers(workerThreads);
    const parser::ParallelFor parallelFor = [&workers](
        std::size_t count, const std::function<void(std::size_t)>& task)
    {
        workers.ParallelFor(count, task);
    };
    parser::FileCatalog layoutCatalog({}, fileSnapshot);
    parser::FileCatalog fileCatalog({}, fileSnapshot);
    layoutCatalog.SetParallelFor(parallelFor);
    fileCatalog.SetParallelFor(parallelFor);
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
            return {};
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
        return {};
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
            return {};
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
        return {};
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
        return {};
    }

    parser::ParseWorkspace workspace;
    progress("parse_content");
    if (!fileCatalog.Parse(parsers, workspace, diagnostics))
    {
        AppendDiagnostics(diagnostics, workspace, report.diagnostics);
        report.status = StandaloneSessionStatus::ParseFailed;
        report.message = "Authoring source parsing failed";
        return {};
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
        return {};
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
                content->boundNativeInteractions.insert(
                    content->boundNativeInteractions.end(),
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
            return {};
        }
    }

    const bool retainInteractionsOnly =
        config.nativeSourceRetention == NativeSourceRetention::Interactions;
    prepared->retainInteractionsOnly = retainInteractionsOnly;
    auto& replaySources = prepared->replaySources;
    std::set<std::string> replayContentTypes;
    std::set<const parser::NativeStateLayout*> replayLayouts;
    for (const auto& file : workspace.files)
    {
        const auto* doc = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        if (file.catalog.disposition != parser::CatalogDisposition::Active || !doc || !*doc || !(*doc)->stateLayout
            || !replayLayouts.insert((*doc)->stateLayout.get()).second) continue;
        for (const auto& field : (*doc)->stateLayout->fields)
        {
            if (!field.replay) continue;
            const auto& subjectType = (*doc)->stateLayout->subjectEntityType;
            const auto existing = std::find_if(replaySources.begin(), replaySources.end(), [&](const auto& source) {
                return source.subjectType == subjectType && source.field.componentName == field.componentName
                    && source.field.targetName == field.targetName;
            });
            if (existing != replaySources.end())
            {
                const auto& prior = *existing->field.replay;
                if (prior.contentType == field.replay->contentType && prior.groups == field.replay->groups
                    && prior.effect == field.replay->effect && prior.after == field.replay->after
                    && existing->field.recordValueMember == field.recordValueMember) continue;
                report.status = StandaloneSessionStatus::NativeStateBindFailed;
                report.message = "conflicting record replay declarations for " + field.componentName + "." + field.targetName;
                return {};
            }
            replayContentTypes.insert(field.replay->contentType);
            replaySources.push_back({subjectType, field, {}});
        }
    }
    std::vector<std::shared_ptr<parser::NativeSourceDocument>> replayDocuments;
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
        if (*document && file.catalog.disposition == parser::CatalogDisposition::Active && replayContentTypes.count((*document)->contentType))
            replayDocuments.push_back(*document);
        else if (retainInteractionsOnly && *document) (*document)->SetOperators({});
        if (*document && (*document)->stateLayout) prepared->stateSources.push_back(*document);
        if (!retainInteractionsOnly || (*document && interactionBindings.count((*document)->bindingName)))
            content->nativeSources.push_back(*document);
    }
    content->sourceMap = std::move(workspace.sourceMap);
    progress("release_parse_workspace");
    workspace = parser::ParseWorkspace{};
    progress("parse_workspace_released");

    content->initialWorldPrograms = authoringSession->InitialWorldPrograms();
    prepared->assemblies = authoringSession->ReleaseNativeAssemblies();
    progress("release_build_data");
    content->data = authoringSession->ReleaseRuntimeData();
    authoringSession.reset();
    progress("build_data_released");
    for (auto& replay : replaySources) CompileRecordEffects(replay, replayDocuments, *content->data);
    if (retainInteractionsOnly) for (const auto& document : replayDocuments) document->SetOperators({});
    replayDocuments.clear();
    ProfileNativeSourceMemory(content->nativeSources, content->sourceMap, config.memoryProfile);
    ProfileCatalogMemory(content->data->catalog, content->data->staticDefinitions, config.memoryProfile);
    progress("build_world");
    world::InitialWorldBuildReport worldReport;
    if (!world::InitialWorldBuilder{}.Build(content->data->catalog, prepared->baseline, worldReport))
    {
        report.status = StandaloneSessionStatus::WorldBuildFailed;
        report.message = "initial Authoritative World construction failed";
        report.worldIssues = std::move(worldReport.issues);
        return {};
    }
    progress("world_built");
    ProfileWorldMemory(prepared->baseline, content->data->catalog, "world_built", config.memoryProfile);
    progress("prepare_history_inputs");
    std::vector<const parser::NativeSourceDocument*> documents;
    std::set<const parser::NativeStateLayout*> layouts;
    for (const auto& document : prepared->stateSources)
    {
        documents.push_back(document.get());
        layouts.insert(document->stateLayout.get());
    }
    for (const auto& assembly : prepared->assemblies)
        layouts.insert(&assembly.layout.state);
    parser::DiagnosticBag historyDiagnostics;
    prepared->stateInputsReady = authoring::CollectNativeStateInputs(documents, content->data->catalog,
        &content->data->staticDefinitions, prepared->stateInputs, historyDiagnostics);
    for (const auto& input : prepared->stateInputs)
        if (input.timeline) layouts.insert(input.timeline->layout.get());
    prepared->stateIndex = authoring::PrepareNativeStateCatalogIndex(content->data->catalog,
        std::vector<const parser::NativeStateLayout*>(layouts.begin(), layouts.end()));
    std::set<kernel::EntityTypeId> assemblyTypes;
    bool knownAssemblyTypes = true;
    for (const auto& assembly : prepared->assemblies)
    {
        assemblyTypes.insert(kernel::StableEntityTypeId(assembly.layout.state.subjectEntityType));
        if (!assembly.selector || !assembly.selector->state || !assembly.selector->state->layout)
        {
            knownAssemblyTypes = false;
            break;
        }
        assemblyTypes.insert(kernel::StableEntityTypeId(assembly.selector->state->layout->subjectEntityType));
    }
    if (prepared->stateInputsReady && knownAssemblyTypes)
    {
        kernel::WorldTransaction transaction;
        auto slice = authoring::PrepareNativeStateInvariantSlice(prepared->stateInputs, content->data->catalog,
            *prepared->stateIndex, assemblyTypes, transaction);
        if (slice && !transaction.commands.empty())
        {
            auto staged = prepared->baseline;
            const auto applied = world::WorldTransactionExecutor{}.ApplyStaged(staged, transaction, content->data->catalog, 0);
            if (applied)
                prepared->invariant = StandaloneSessionPreparation::InvariantHistory{
                    staged.Components(), std::move(slice), transaction.commands.size()};
            else progress("history_invariant_fallback: command_index=" + std::to_string(applied.commandIndex));
        }
    }
    progress("history_invariant_materialized: commands=" + std::to_string(prepared->invariant ? prepared->invariant->commands : 0));
    AppendDiagnostics(historyDiagnostics, content->sourceMap, prepared->stateDiagnostics);
    prepared->content = std::move(content);
    prepared->diagnostics = report.diagnostics;
    report.message = "Standalone Dillen content is prepared";
    return prepared;
}

bool StandaloneSession::Start(const StandaloneSessionConfig& config, StandaloneSessionReport& report)
{
    Reset();
    if (config.nativeStateDate && !parser::IsValidNativeStateDate(*config.nativeStateDate))
    {
        report = {};
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message = "native state date must have positive components";
        return false;
    }
    auto prepared = Prepare(config, report);
    if (!prepared) return false;
    StandaloneStartOptions options;
    options.nativeStateDate = config.nativeStateDate;
    options.worldClock = config.worldClock;
    options.eventRetention = config.eventRetention;
    options.progress = config.progress;
    options.memoryProfile = config.memoryProfile;
    options.memoryProfileProgram = config.memoryProfileProgram;
    options.workerThreads = config.workerThreads;
    return StartPrepared(std::move(prepared), options, report);
}

bool StandaloneSession::StartPrepared(Prepared prepared, const StandaloneStartOptions& options, StandaloneSessionReport& report)
{
    Reset();
    report = {};
    if (!prepared || (options.nativeStateDate && !parser::IsValidNativeStateDate(*options.nativeStateDate))
        || (!options.nativeStateDate && !prepared->content->initialWorldPrograms.empty()))
    {
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message = !prepared ? "no prepared standalone content" : !options.nativeStateDate
            ? "initial world programs require an explicit native state date" : "native state date must have positive components";
        return false;
    }
    const auto progress = [&](const std::string& phase) { if (options.progress) options.progress(phase); };
    const auto& programs = prepared->content->initialWorldPrograms;
    std::size_t stop = programs.size();
    if (!options.pauseAfterInitialProgram.empty())
    {
        const auto matches = [&](const auto& program) { return program.programName == options.pauseAfterInitialProgram; };
        const auto phase = std::find_if(programs.begin(), programs.end(), matches);
        if (phase == programs.end() || std::find_if(std::next(phase), programs.end(), matches) != programs.end())
        {
            report.status = StandaloneSessionStatus::InvalidConfiguration;
            report.message = "expected one initial world program named " + options.pauseAfterInitialProgram;
            return false;
        }
        stop = static_cast<std::size_t>(std::distance(programs.begin(), phase)) + 1;
    }
    const auto workerThreads = ConfiguredWorkerThreads(options.workerThreads);
    if (!workers_ || workers_->Threads() != workerThreads)
        workers_ = std::make_unique<kernel::WorkerPool>(workerThreads);
    report.diagnostics = prepared->diagnostics;
    content_ = prepared->content;
    const auto* invariant = options.nativeStateDate && prepared->invariant ? &*prepared->invariant : nullptr;
    const auto& base = prepared->baseline;
    world_ = invariant ? world::AuthoritativeWorld(base.Entities(), invariant->components, base.Relations(), base.Mechanisms(),
        base.AlgorithmEvents(), base.RngStreams(), base.Tick(), base.Revision()) : base;
    progress("fork_static_world");
    const auto dateLabel = options.nativeStateDate
        ? std::to_string(options.nativeStateDate->year) + "." + std::to_string(options.nativeStateDate->month) + "."
            + std::to_string(options.nativeStateDate->day) : std::string("none");
    std::size_t reusedCommands = 0;
    if (options.nativeStateDate)
    {
        progress("initialize_history");
        parser::DiagnosticBag stateDiagnostics;
        std::vector<authoring::BoundNativeStateWrite> writes;
        report.diagnostics.insert(report.diagnostics.end(), prepared->stateDiagnostics.begin(), prepared->stateDiagnostics.end());
        bool stateBound = prepared->stateInputsReady && authoring::BindPreparedNativeStateInputs(prepared->stateInputs,
            content_->data->catalog, *options.nativeStateDate, writes, stateDiagnostics, prepared->stateIndex.get(),
            invariant ? invariant->slice.get() : nullptr, reusedCommands);
        if (stateBound)
        {
            stateBound = authoring::AppendNativeAssemblyWrites(prepared->assemblies,
                content_->data->catalog, *options.nativeStateDate, writes, stateDiagnostics, prepared->stateIndex.get());
        }
        AppendDiagnostics(stateDiagnostics, content_->sourceMap, report.diagnostics);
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
                    world_, transaction, content_->data->catalog, 0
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
                        stateDiagnostics, content_->sourceMap, report.diagnostics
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
    progress("history_invariant_reused: date=" + dateLabel + " commands=" + std::to_string(reusedCommands));
    initialization_ = std::make_unique<StandaloneInitializationContinuation>();
    if (options.nativeStateDate)
        for (const auto& replay : prepared->replaySources)
            SelectRecordEffects(replay, world_, *content_->data, initialization_->recordEffects, report.diagnostics);
    const bool retainInteractionsOnly = prepared->retainInteractionsOnly;
    prepared.reset();
    progress("history_temporaries_released");
    if (retainInteractionsOnly)
        progress("native_sources_released: stage=history session_retained=" + std::to_string(content_->nativeSources.size()));
    ProfileWorldMemory(world_, content_->data->catalog, "history_loaded", options.memoryProfile);
    runtime_ = std::make_unique<runtime::KernelRuntime>(
        world_,
        content_->data->catalog,
        options.eventRetention
    );
    runtime_->SetWorkerPool(workers_.get());
    if (options.worldClock && !InitializeWorldClock(*runtime_, *options.worldClock, report.message))
    {
        report.status = StandaloneSessionStatus::ClockInitializationFailed;
        Reset();
        return false;
    }
    return RunInitialPrograms(stop, options, report);
}

bool StandaloneSession::HasDeferredInitialization() const noexcept
{
    return IsReady() && initialization_ && initialization_->pausedAt.has_value();
}

bool StandaloneSession::FinishInitialization(StandaloneSessionReport& report, std::function<void(const std::string&)> progress)
{
    report = {};
    if (!IsReady())
    {
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message = "cannot finish an unstarted standalone session";
        return false;
    }
    if (!initialization_)
    {
        report.message = "Standalone Dillen session is ready";
        return true;
    }
    if (!initialization_->pausedAt)
    {
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message = "standalone initialization is already running";
        return false;
    }
    report.diagnostics = std::move(initialization_->priorDiagnostics);
    if (*initialization_->pausedAt != std::make_pair(world_.Tick(), world_.Revision()))
    {
        report.status = StandaloneSessionStatus::InitialWorldProgramFailed;
        report.message = "world changed while its opening initialization was paused; staged session discarded";
        Reset();
        return false;
    }
    initialization_->pausedAt.reset();
    StandaloneStartOptions options;
    options.progress = std::move(progress);
    if (options.progress) options.progress("initialization_resumed: workers=" + std::to_string(workers_->Threads()));
    return RunInitialPrograms(content_->initialWorldPrograms.size(), options, report);
}

bool StandaloneSession::RunInitialPrograms(std::size_t stop, const StandaloneStartOptions& options, StandaloneSessionReport& report)
{
    const auto progress = [&](const std::string& phase) { if (options.progress) options.progress(phase); };
    auto& recordEffects = initialization_->recordEffects;
    while (initialization_->nextProgram < stop)
    {
        const auto& initializer = content_->initialWorldPrograms[initialization_->nextProgram];
        if (initializer.programName == options.memoryProfileProgram)
            ProfileWorldMemory(world_, content_->data->catalog, "before_initializer:" + initializer.programName, options.memoryProfile);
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
                AppendDiagnostics(initializerDiagnostics, content_->sourceMap, report.diagnostics);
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
        if (initializer.programName == options.memoryProfileProgram)
            ProfileWorldMemory(world_, content_->data->catalog, "after_initializer:" + initializer.programName, options.memoryProfile);
        const auto phase = recordEffects.find(initializer.programName);
        if (phase != recordEffects.end())
        {
            if (options.progress) progress("replay_history: " + initializer.programName + " records=" + std::to_string(phase->second.size()));
            for (const auto& entry : phase->second)
            {
                runtime::SemanticEffectArguments arguments;
                arguments.subject = runtime::SemanticScopeSubject{
                    kernel::AlgorithmSemanticScopeSubjectKind::Entity, entry.type.value, entry.subject.value, {}};
                const auto result = runtime_->ApplySemanticTransaction(*entry.transaction, arguments, 0, policy);
                if (!result) report.diagnostics.push_back("history replay failed " + entry.identity + " for Entity "
                    + std::to_string(entry.subject.value) + ": " + (result.effects.message.empty() ? result.precondition.message : result.effects.message));
            }
            recordEffects.erase(phase);
            if (options.progress) progress("replay_history_complete: " + initializer.programName);
        }
        ++initialization_->nextProgram;
    }
    if (initialization_->nextProgram != content_->initialWorldPrograms.size())
    {
        initialization_->pausedAt.emplace(world_.Tick(), world_.Revision());
        initialization_->priorDiagnostics = report.diagnostics;
        report.status = StandaloneSessionStatus::Ready;
        report.message = "Standalone opening paused after " + content_->initialWorldPrograms[stop - 1].programName;
        progress("initialization_deferred: " + content_->initialWorldPrograms[stop - 1].programName);
        return true;
    }
    for (const auto& phase : recordEffects)
        report.diagnostics.push_back("history replay skipped: missing initialization phase " + phase.first);
    initialization_.reset();
    report.status = StandaloneSessionStatus::Ready;
    report.message = "Standalone Dillen session is ready";
    progress("initialization_complete");
    return true;
}

void StandaloneSession::Reset()
{
    initialization_.reset();
    runtime_.reset();
    world_ = {};
    content_.reset();
}

bool StandaloneSession::IsReady() const noexcept
{
    return runtime_ != nullptr && content_ != nullptr;
}

const kernel::FrozenRuntimeCatalog& StandaloneSession::Catalog() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->data->catalog;
}

const kernel::StaticDefinitionRegistry& StandaloneSession::StaticDefinitions() const
{
    if (!IsReady()) throw std::logic_error("Standalone session is not ready");
    return content_->data->staticDefinitions;
}

const std::vector<presentation_contract::PresentationAsset>&
StandaloneSession::PresentationAssets() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->data->presentationAssets;
}

presentation_contract::PresentationFingerprint
StandaloneSession::PresentationFingerprint() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->data->presentationFingerprint;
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
    return content_->nativeSources;
}

const authoring::NativeEffectCommand* StandaloneSession::FindNativeEffectCommand(
    const std::string& library, const std::string& operation) const
{
    if (!IsReady()) return nullptr;
    const auto& commands = content_->data->nativeCommands;
    const auto found = commands.find({library, operation});
    return found == commands.end() ? nullptr : &found->second;
}

const std::vector<authoring::BoundNativeInteraction>&
StandaloneSession::BoundNativeInteractions() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->boundNativeInteractions;
}

const source::SourceMap& StandaloneSession::AuthoringSourceMap() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->sourceMap;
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
