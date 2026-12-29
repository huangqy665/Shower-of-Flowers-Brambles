#include "prepared_content.hpp"
#include "catalog_archive.hpp"
#include "runtime_persistence.hpp"

#include <algorithm>
#include <array>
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

bool BuildBaseline(const std::shared_ptr<const StandaloneSessionContent>& content, PreparedHistory& history,
    const StandaloneMemoryProfileSink& memoryProfile, const std::function<void(const std::string&)>& observer,
    StandaloneSessionReport& report)
{
    const auto progress = [&](const std::string& phase) { if (observer) observer(phase); };
    progress("build_world");
    world::InitialWorldBuildReport worldReport;
    if (!world::InitialWorldBuilder{}.Build(content->data->catalog, history.baseline, worldReport))
    {
        report.status = StandaloneSessionStatus::WorldBuildFailed;
        report.message = "initial Authoritative World construction failed";
        report.worldIssues = std::move(worldReport.issues);
        return false;
    }
    progress("world_built");
    ProfileWorldMemory(history.baseline, content->data->catalog, "world_built", memoryProfile);
    progress("prepare_history_inputs");
    std::vector<const parser::NativeSourceDocument*> documents;
    std::set<const parser::NativeStateLayout*> layouts;
    for (const auto& document : history.stateSources)
    {
        documents.push_back(document.get());
        layouts.insert(document->stateLayout.get());
    }
    for (const auto& assembly : history.assemblies)
        layouts.insert(&assembly.layout.state);
    parser::DiagnosticBag historyDiagnostics;
    history.stateInputsReady = authoring::CollectNativeStateInputs(documents, content->data->catalog,
        &content->data->staticDefinitions, history.stateInputs, historyDiagnostics);
    for (const auto& input : history.stateInputs)
        if (input.timeline) layouts.insert(input.timeline->layout.get());
    history.stateIndex = authoring::PrepareNativeStateCatalogIndex(content->data->catalog,
        std::vector<const parser::NativeStateLayout*>(layouts.begin(), layouts.end()));
    std::set<kernel::EntityTypeId> assemblyTypes;
    bool knownAssemblyTypes = true;
    for (const auto& assembly : history.assemblies)
    {
        assemblyTypes.insert(kernel::StableEntityTypeId(assembly.layout.state.subjectEntityType));
        if (!assembly.selector || !assembly.selector->state || !assembly.selector->state->layout)
        {
            knownAssemblyTypes = false;
            break;
        }
        assemblyTypes.insert(kernel::StableEntityTypeId(assembly.selector->state->layout->subjectEntityType));
    }
    if (history.stateInputsReady && knownAssemblyTypes)
    {
        kernel::WorldTransaction transaction;
        auto slice = authoring::PrepareNativeStateInvariantSlice(history.stateInputs, content->data->catalog,
            *history.stateIndex, assemblyTypes, transaction);
        if (slice && !transaction.commands.empty())
        {
            auto staged = history.baseline;
            const auto applied = world::WorldTransactionExecutor{}.ApplyStaged(staged, transaction, content->data->catalog, 0);
            if (applied)
                history.invariant = PreparedHistory::InvariantHistory{
                    staged.Components(), std::move(slice), transaction.commands.size()};
            else progress("history_invariant_fallback: command_index=" + std::to_string(applied.commandIndex));
        }
    }
    progress("history_invariant_materialized: commands=" + std::to_string(history.invariant ? history.invariant->commands : 0));
    AppendDiagnostics(historyDiagnostics, content->sourceMap, history.stateDiagnostics);
    return true;
}

}

static std::shared_ptr<StandaloneSessionPreparation> PrepareContent(
    const StandaloneSessionConfig& config, StandaloneSessionReport& report)
{
    report = {};
    auto prepared = std::make_shared<PreparedHistory>();
    auto content = std::make_shared<StandaloneSessionContent>();
    const std::size_t workerThreads = ConfiguredWorkerThreads(config.workerThreads);
    const auto progress = [&](const std::string& phase) {
        if (config.progress) config.progress(phase);
    };
    std::shared_ptr<StandaloneSessionPreparation> bundle;
    try
    {
        progress("validate_inputs");
        bundle = std::make_shared<StandaloneSessionPreparation>(config);
        if (bundle->products.Enabled())
        {
            progress("input_identity: " + bundle->products.Identity());
            if (!bundle->products.Refresh() && (bundle->products.Required() || bundle->products.Contains("history.pack"))
                && RestoreContent(*bundle, workerThreads))
            {
                report.diagnostics = bundle->diagnostics;
                report.message = "Loaded frozen Dillen content";
                progress("content_hit");
                return bundle;
            }
            if (bundle->products.Required()) throw std::runtime_error("Prepared content is required but missing");
            progress("content_miss");
        }
    }
    catch (const std::exception& error)
    {
        report.status = StandaloneSessionStatus::CatalogBuildFailed;
        report.message = error.what();
        return {};
    }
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
    for (auto& source : sources)
    {
        std::error_code pathError;
        if (bundle->products.Enabled() && !source.root.empty())
            source.root = std::filesystem::absolute(source.root, pathError).lexically_normal();
        if (source.name.empty()
            || source.root.empty()
            || pathError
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
    auto runtimeData = authoringSession->ReleaseRuntimeData();
    authoringSession.reset();
    progress("build_data_released");
    try
    {
        initialization::PrepareScripts(*runtimeData, workerThreads);
        content->data = std::move(runtimeData);
    }
    catch (const std::exception& error)
    {
        report.status = StandaloneSessionStatus::NativeSemanticBindFailed;
        report.message = error.what();
        return {};
    }
    for (auto& replay : replaySources) CompileRecordEffects(replay, replayDocuments, *content->data);
    if (retainInteractionsOnly) for (const auto& document : replayDocuments) document->SetOperators({});
    replayDocuments.clear();
    ProfileNativeSourceMemory(content->nativeSources, content->sourceMap, config.memoryProfile);
    ProfileCatalogMemory(content->data->catalog, content->data->staticDefinitions, config.memoryProfile);
    bundle->content = std::move(content);
    bundle->diagnostics = report.diagnostics;
    if (config.preparation != SessionPreparation::ContentOnly
        && !BuildBaseline(bundle->content, *prepared, config.memoryProfile, config.progress, report)) return {};
    if (bundle->products.Enabled())
    {
        try
        {
            progress("store_content");
            if (initialization::ProductStore(config).Identity() != bundle->products.Identity())
                throw std::runtime_error("Inputs changed during content compilation");
            StoreContent(*bundle, *prepared);
            progress("content_stored");
        }
        catch (const std::exception& error)
        {
            report.status = StandaloneSessionStatus::CatalogBuildFailed;
            report.message = error.what();
            return {};
        }
    }
    if (config.preparation != SessionPreparation::ContentOnly) bundle->history = std::move(prepared);
    report.message = "Standalone Dillen content is prepared";
    return bundle;
}

static void ValidateOpening(StandaloneSession& session, const StandaloneStartOptions& options)
{
    if (session.HasDeferredInitialization() || !session.Runtime().CanCaptureOpening())
        throw std::runtime_error("Incomplete prepared world for opening");
    if (!options.worldClock) return;
    const auto& clock = *options.worldClock;
    WorldClockReading reading;
    std::string message;
    if (!ReadWorldClock(session.Runtime(), clock.binding, reading, message))
        throw std::runtime_error("Cannot validate prepared world clock: " + message);
    if (reading.tick != 0 || reading.date.year != clock.initialDate.year || reading.date.month != clock.initialDate.month
        || reading.date.day != clock.initialDate.day || reading.date.unit != clock.initialDate.unit)
        throw std::runtime_error("Prepared world clock does not match opening");
}

StandaloneSession::Prepared StandaloneSession::Prepare(
    const StandaloneSessionConfig& config, StandaloneSessionReport& report)
{
    auto prepared = PrepareContent(config, report);
    if (prepared && config.preparation == SessionPreparation::ContentOnly)
    {
        prepared->openings.emplace();
        return prepared;
    }
    if (!prepared || !config.openings) return prepared;
    const auto fail = [&](const std::string& message) -> Prepared {
        report.status = StandaloneSessionStatus::WorldBuildFailed;
        report.message = message;
        return {};
    };
    const bool exporting = config.preparation == SessionPreparation::ExportOpenings;
    if (config.eventRetention != runtime::WorldEventRetention::DispatchOnly
        || (exporting && !prepared->products.Enabled()))
        return fail("Opening preparation requires dispatch-only worlds and a persistent store for export");
    const auto& source = *config.openings;
    const auto type = kernel::StableStaticDefinitionTypeId(source.definitionType);
    std::set<std::array<std::uint32_t, 3>> dates;
    for (const auto& definition : prepared->content->data->staticDefinitions.All())
    {
        if (definition.type != type) continue;
        const auto field = definition.fields.find(source.dateField);
        const auto* value = field == definition.fields.end() ? nullptr : std::get_if<std::string>(&field->second.data);
        parser::NativeStateDate date;
        if (!value || !parser::ParseNativeStateDate(*value, date) || !parser::IsValidNativeStateDate(date))
            return fail("Invalid opening date in " + definition.canonicalName + "." + source.dateField);
        dates.insert({date.year, date.month, date.day});
    }
    if (dates.empty()) return fail("No opening definitions of type " + source.definitionType);
    const auto progress = [&](const std::string& stage) { if (config.progress) config.progress(stage); };
    std::map<std::string, runtime::KernelRuntime::Opening> openings;
    StandaloneSession staging;
    StandaloneStartOptions options;
    options.worldClock = config.worldClock;
    options.progress = config.progress;
    options.workerThreads = config.workerThreads;
    options.eventRetention = config.eventRetention;
    options.memoryProfile = config.memoryProfile;
    options.memoryProfileProgram = config.memoryProfileProgram;
    for (const auto& [year, month, day] : dates)
    {
        const auto label = std::to_string(year) + "." + std::to_string(month) + "." + std::to_string(day);
        options.nativeStateDate = parser::NativeStateDate{year, month, day};
        if (options.worldClock) options.worldClock->initialDate = {year, month, day, 0};
        const auto key = initialization::BookmarkProduct(options);
        progress("prepare_opening: " + label);
        StandaloneSessionReport openingReport;
        if (!staging.StartPrepared(prepared, options, openingReport))
        {
            report = std::move(openingReport);
            report.message = label + ": " + report.message;
            return {};
        }
        if (!prepared->products.Enabled())
        {
            try { ValidateOpening(staging, options); }
            catch (const std::exception& error) { return fail(label + ": " + error.what()); }
        }
        if (exporting)
        {
            if (!staging.Runtime().CanCaptureOpening() || !prepared->products.Contains(key))
                return fail("Incomplete prepared world for opening " + label);
        }
        else
        {
            auto opening = staging.Runtime().CaptureOpening();
            if (!opening) return fail("Cannot capture opening " + label);
            openings.emplace(key, std::move(*opening));
        }
        staging.Reset();
        progress((exporting ? "opening_verified: " : "opening_ready: ") + label);
    }
    prepared->history.reset();
    prepared->openings.emplace(std::move(openings));
    report.message = "Prepared openings: " + std::to_string(dates.size());
    progress("openings_sealed: " + std::to_string(dates.size()));
    return prepared;
}

bool StandaloneSession::RestorePrepared(Prepared prepared, const std::vector<std::uint8_t>& bytes,
    runtime::WorldEventRetention retention, std::string& message)
{
    if (!prepared) { message = "No prepared catalog for restoration"; return false; }
    Reset();
    content_ = prepared->content;
    if (!workers_) workers_ = std::make_unique<kernel::WorkerPool>(ConfiguredWorkerThreads(0));
    runtime_ = std::make_unique<runtime::KernelRuntime>(world_, content_->data->catalog, retention);
    runtime_->SetWorkerPool(workers_.get());
    const auto loaded = persistence::RuntimePersistenceService{}.Load(*runtime_, bytes);
    message = loaded.message;
    if (!loaded) Reset();
    return static_cast<bool>(loaded);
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
    if (prepared->openings)
    {
        const auto entry = prepared->openings->find(initialization::BookmarkProduct(options));
        if (entry == prepared->openings->end() || !options.pauseAfterInitialProgram.empty())
        {
            report.status = StandaloneSessionStatus::InvalidConfiguration;
            report.message = "Selected opening was not prepared; rebuild the declared openings";
            return false;
        }
        const auto workerThreads = ConfiguredWorkerThreads(options.workerThreads);
        if (!workers_ || workers_->Threads() != workerThreads)
            workers_ = std::make_unique<kernel::WorkerPool>(workerThreads);
        content_ = prepared->content;
        runtime_ = runtime::KernelRuntime::FromOpening(world_, content_->data->catalog, entry->second);
        if (!runtime_)
        {
            Reset();
            report.status = StandaloneSessionStatus::WorldBuildFailed;
            report.message = "Opening and prepared catalog do not match";
            return false;
        }
        runtime_->SetWorkerPool(workers_.get());
        report.message = "Selected prepared opening";
        progress("opening_activated");
        return true;
    }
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
    const auto products = prepared->products;
    const auto useBookmark = products.Enabled() && stop == programs.size()
        && options.eventRetention == runtime::WorldEventRetention::DispatchOnly;
    const std::string bookmark = useBookmark ? initialization::BookmarkProduct(options) : std::string{};
    std::shared_ptr<const PreparedHistory> history;
    try
    {
        if (useBookmark)
        {
            std::vector<std::uint8_t> bytes;
            if (!products.Refresh() && products.Read(bookmark, bytes))
            {
                if (!RestorePrepared(prepared, bytes, options.eventRetention, report.message))
                    throw std::runtime_error("Invalid prepared bookmark: " + report.message);
                ValidateOpening(*this, options);
                progress("bookmark_hit");
                return true;
            }
            progress("bookmark_miss");
        }
        if (products.Required()) throw std::runtime_error("Prepared bookmark is required but missing");
        std::lock_guard lock(prepared->historyMutex);
        if (!prepared->history)
        {
            auto restored = std::make_shared<PreparedHistory>();
            RestoreHistory(*prepared, *restored);
            if (!BuildBaseline(prepared->content, *restored, options.memoryProfile, options.progress, report)) return false;
            prepared->history = std::move(restored);
            progress("history_hit");
        }
        history = prepared->history;
    }
    catch (const std::exception& error)
    {
        report.status = StandaloneSessionStatus::WorldBuildFailed;
        report.message = error.what();
        Reset();
        return false;
    }
    content_ = prepared->content;
    const auto* invariant = options.nativeStateDate && history->invariant ? &*history->invariant : nullptr;
    const auto& base = history->baseline;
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
        report.diagnostics.insert(report.diagnostics.end(), history->stateDiagnostics.begin(), history->stateDiagnostics.end());
        bool stateBound = history->stateInputsReady && authoring::BindPreparedNativeStateInputs(history->stateInputs,
            content_->data->catalog, *options.nativeStateDate, writes, stateDiagnostics, history->stateIndex.get(),
            invariant ? invariant->slice.get() : nullptr, reusedCommands);
        if (stateBound)
        {
            stateBound = authoring::AppendNativeAssemblyWrites(history->assemblies,
                content_->data->catalog, *options.nativeStateDate, writes, stateDiagnostics, history->stateIndex.get());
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
        for (const auto& replay : history->replaySources)
            SelectRecordEffects(replay, world_, *content_->data, initialization_->recordEffects, report.diagnostics);
    const bool retainInteractionsOnly = prepared->retainInteractionsOnly;
    history.reset();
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
    if (!RunInitialPrograms(stop, options, report)) return false;
    if (useBookmark && !runtime_->PendingAlgorithmEventCount())
    {
        try
        {
            ValidateOpening(*this, options);
            std::vector<std::uint8_t> bytes;
            const auto saved = persistence::RuntimePersistenceService{}.Save(*runtime_, bytes);
            if (!saved) throw std::runtime_error("Cannot capture prepared world: " + saved.message);
            products.Write(bookmark, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
            progress("bookmark_stored: " + std::to_string(bytes.size()));
        }
        catch (const std::exception& error)
        {
            report.status = StandaloneSessionStatus::WorldBuildFailed;
            report.message = error.what();
            Reset();
            return false;
        }
    }
    return true;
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
        const auto program = kernel::StableContextProgramId(initializer.programName);
        const auto failure = [&](kernel::EntityId subject, const runtime::SemanticTransactionResult& result) {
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
        };
        const auto batch = initializer.whileEligibleLimit == 0
            ? runtime_->TryApplyContextBatch(program, type, subjects, policy)
            : std::nullopt;
        std::uint64_t executions = 0;
        if (batch)
        {
            if (batch->rejected) return failure(batch->rejected, batch->failure);
            executions = subjects.size();
            peakInstructions = batch->peakInstructions;
            peakCommands = batch->peakCommands;
        }
        else
        {
            for (const auto subject : subjects)
            {
                runtime::SemanticEffectArguments arguments;
                arguments.subject = runtime::SemanticScopeSubject{
                    kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, subject.value, {}};
                for (std::uint32_t iteration = 0;; ++iteration)
                {
                    if (initializer.whileEligibleLimit && iteration == initializer.whileEligibleLimit)
                    {
                        runtime::SemanticTransactionResult limit;
                        limit.precondition = runtime_->CheckContextProgram(program, arguments, policy);
                        if (limit.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch) break;
                        if (limit.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match)
                            limit.precondition.message = "initializer still eligible at while_eligible_limit";
                        return failure(subject, limit);
                    }
                    const auto result = runtime_->ApplyContextProgram(program, std::nullopt, arguments, 0, policy);
                    if (!result)
                    {
                        if (initializer.whileEligibleLimit && result.status == runtime::SemanticTransactionStatus::PreconditionRejected
                            && result.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch) break;
                        return failure(subject, result);
                    }
                    ++executions;
                    peakInstructions = std::max(peakInstructions, result.budget.instructionsConsumed);
                    peakCommands = std::max(peakCommands, result.effects.commands.size());
                    if (!initializer.whileEligibleLimit) break;
                }
            }
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
        progress("initialize_program_complete: " + initializer.programName
            + " subjects=" + std::to_string(subjects.size())
            + " executions=" + std::to_string(executions)
            + " batch=" + (batch ? "yes" : "no")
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

}
