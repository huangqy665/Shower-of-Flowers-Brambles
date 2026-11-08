#include "standalone_session.hpp"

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

    authoring_ = std::make_unique<authoring::AuthoringSession>(
        config.rulesets
    );
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::Resolver resolver;
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    if (!authoring_->Register(templates, parsers, resolver)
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
    parser::FileCatalog layoutCatalog;
    parser::FileCatalog fileCatalog;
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
    if (!fileCatalog.Parse(parsers, workspace, diagnostics))
    {
        AppendDiagnostics(diagnostics, workspace, report.diagnostics);
        report.status = StandaloneSessionStatus::ParseFailed;
        report.message = "Authoring source parsing failed";
        Reset();
        return false;
    }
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

    if (config.requireNativeSemanticBinding)
    {
        parser::DiagnosticBag nativeDiagnostics;
        bool nativeBound = true;
        for (const parser::ParsedFile& file : workspace.files)
        {
            const auto* document = file.result.artifact.As<
                std::shared_ptr<parser::NativeSourceDocument>>();
            if (document == nullptr || !*document) continue;
            std::vector<authoring::BoundNativeInteraction> bound;
            if (authoring::BindNativeSourceDocument(
                    **document, bound, nativeDiagnostics)
                && authoring::ResolveNativeInteractionPredicates(
                    bound, authoring_->RuntimeCatalog(), nativeDiagnostics)
                && authoring::ResolveNativeInteractionEffects(
                    bound, authoring_->RuntimeCatalog(), nativeDiagnostics))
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

    world::InitialWorldBuildReport worldReport;
    if (!world::InitialWorldBuilder{}.Build(
            authoring_->RuntimeCatalog(),
            world_,
            worldReport))
    {
        report.status = StandaloneSessionStatus::WorldBuildFailed;
        report.message = "initial Authoritative World construction failed";
        report.worldIssues = std::move(worldReport.issues);
        Reset();
        return false;
    }
    if (config.nativeStateDate)
    {
        parser::DiagnosticBag stateDiagnostics;
        std::vector<authoring::BoundNativeStateWrite> writes;
        std::vector<const parser::NativeSourceDocument*> stateDocuments;
        for (const parser::ParsedFile& file : workspace.files)
        {
            const auto* document = file.result.artifact.As<
                std::shared_ptr<parser::NativeSourceDocument>>();
            if (document == nullptr || !*document
                || !(*document)->stateLayout) continue;
            stateDocuments.push_back(document->get());
        }
        bool stateBound = authoring::BindNativeStateDocuments(
            stateDocuments, authoring_->RuntimeCatalog(),
            *config.nativeStateDate, writes, stateDiagnostics, &authoring_->StaticDefinitions()
        );
        if (stateBound)
        {
            stateBound = authoring::AppendNativeAssemblyWrites(authoring_->NativeAssemblies(),
                authoring_->RuntimeCatalog(), *config.nativeStateDate, writes, stateDiagnostics);
        }
        AppendDiagnostics(stateDiagnostics, workspace, report.diagnostics);
        if (!stateBound || stateDiagnostics.HasErrors())
        {
            report.status = StandaloneSessionStatus::NativeStateBindFailed;
            report.message = "native state binding failed";
            Reset();
            return false;
        }
        if (!writes.empty())
        {
            kernel::WorldTransaction transaction;
            transaction.commands.reserve(writes.size());
            for (authoring::BoundNativeStateWrite& write : writes)
            {
                transaction.commands.push_back(std::move(write.command));
            }
            const kernel::WorldTransactionResult applied =
                world::WorldTransactionExecutor{}.Apply(
                    world_, transaction, authoring_->RuntimeCatalog(), 0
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
                        stateDiagnostics, workspace, report.diagnostics
                    );
                }
                report.status = StandaloneSessionStatus::NativeStateApplyFailed;
                report.message = "native state transaction failed";
                Reset();
                return false;
            }
        }
    }
    runtime_ = std::make_unique<runtime::KernelRuntime>(
        world_,
        authoring_->RuntimeCatalog()
    );
    if (!authoring_->InitialWorldPrograms().empty() && !config.nativeStateDate)
    {
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message = "initial world programs require an explicit native state date";
        Reset();
        return false;
    }
    for (const auto& initializer : authoring_->InitialWorldPrograms())
    {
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
            if (!result)
            {
                parser::DiagnosticBag initializerDiagnostics;
                initializerDiagnostics.Error("native_state.initial_world_program_failed",
                    "initial world program failed for Entity " + std::to_string(subject.value) + ": " + initializer.programName,
                    initializer.sourceSpan);
                AppendDiagnostics(initializerDiagnostics, workspace, report.diagnostics);
                report.status = StandaloneSessionStatus::InitialWorldProgramFailed;
                report.message = "initial world program failed; staged session discarded";
                Reset();
                return false;
            }
        }
    }
    for (const parser::ParsedFile& file : workspace.files)
    {
        const auto* document = file.result.artifact.As<
            std::shared_ptr<parser::NativeSourceDocument>>();
        if (document != nullptr)
        {
            nativeSources_.push_back(*document);
        }
    }
    authoringSourceMap_ = std::move(workspace.sourceMap);
    report.status = StandaloneSessionStatus::Ready;
    report.message = "Standalone Dillen session is ready";
    return true;
}

void StandaloneSession::Reset()
{
    runtime_.reset();
    nativeSources_.clear();
    boundNativeInteractions_.clear();
    authoringSourceMap_ = {};
    world_ = {};
    authoring_.reset();
}

bool StandaloneSession::IsReady() const noexcept
{
    return runtime_ != nullptr && authoring_ != nullptr;
}

const kernel::FrozenRuntimeCatalog& StandaloneSession::Catalog() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return authoring_->RuntimeCatalog();
}

const std::vector<presentation_contract::PresentationAsset>&
StandaloneSession::PresentationAssets() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return authoring_->PresentationAssets();
}

presentation_contract::PresentationFingerprint
StandaloneSession::PresentationFingerprint() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return authoring_->PresentationFingerprint();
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
