#include <filesystem>
#include "authoring_pipeline.hpp"
#include "language_connector.hpp"
#include "lua_document.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "authoring_parser.hpp"
#include "native_semantic_binding.hpp"
#include "native_definition_binding.hpp"
#include "package_content_digest.hpp"

namespace dillen::authoring {

namespace {



inline constexpr parser::ResolutionPassId kDeclarePass =
    0x44494C4C454E4001ULL;
inline constexpr parser::ResolutionPassId kResolvePass =
    0x44494C4C454E4002ULL;
inline constexpr parser::ResolutionPassId kCompilePass =
    0x44494C4C454E4003ULL;

template <typename Document>
const Document* GetDocument(
    const parser::ParsedFile& file,
    parser::DefinitionTypeId type,
    parser::DiagnosticBag& diagnostics,
    std::string_view label
)
{
    if (file.result.artifact.type != type)
    {
        return nullptr;
    }
    const Document* document = file.result.artifact.As<Document>();
    if (document == nullptr)
    {
        diagnostics.Error(
            "dillen.authoring.artifact_type_mismatch",
            std::string(label) + " parser returned an invalid artifact"
        );
    }
    return document;
}

// Where one static Definition draft was written, so a composition failure can
// name the file and line the author has to go look at rather than an id.
struct StaticDraftSite
{
    const parser::ParsedFile* file = nullptr;
    parser::SourceSpan span;
};

void ApplyStaticDefinitionSource(
    kernel::StaticDefinitionDraft& draft,
    const parser::ParsedFile& file,
    parser::SourceSpan span
)
{
    draft.definition.source.sourceName = file.catalog.sourceLayerName;
    draft.definition.source.virtualPath = std::string(
        file.source->VirtualPath()
    );
    draft.definition.source.line = span.begin.line;
    draft.definition.source.column = span.begin.column;
}

std::string DescribeStaticDeclareResult(
    kernel::StaticDefinitionDeclareResult result
)
{
    switch (result)
    {
    case kernel::StaticDefinitionDeclareResult::Added:
        return "added";
    case kernel::StaticDefinitionDeclareResult::InvalidDefinition:
        return "the Definition's name or identity is not well formed";
    case kernel::StaticDefinitionDeclareResult::SchemasNotFrozen:
        return "static Definition Schemas were not frozen first";
    case kernel::StaticDefinitionDeclareResult::SchemaMissing:
        return "no Schema is registered for this type and schema_version";
    case kernel::StaticDefinitionDeclareResult::UnknownField:
        return "a field is not declared by the Schema";
    case kernel::StaticDefinitionDeclareResult::FieldValueInvalid:
        return "a field value does not satisfy the Schema";
    case kernel::StaticDefinitionDeclareResult::RequiredFieldMissing:
        return "a required field has no value";
    case kernel::StaticDefinitionDeclareResult::DuplicateDefinition:
        return "the Definition is already declared";
    case kernel::StaticDefinitionDeclareResult::IdCollision:
        return "the Definition's id collides with another Definition";
    case kernel::StaticDefinitionDeclareResult::Frozen:
        return "the Registry was already frozen";
    }
    return "the Registry rejected it";
}

std::string DescribeStaticCompositionIssue(
    kernel::StaticDefinitionCompositionIssueCode code
)
{
    switch (code)
    {
    case kernel::StaticDefinitionCompositionIssueCode::DuplicateDraft:
        return "static Definition is declared more than once";
    case kernel::StaticDefinitionCompositionIssueCode::BaseMissing:
        return "static Definition extends a base that does not exist";
    case kernel::StaticDefinitionCompositionIssueCode::BaseTypeMismatch:
        return "static Definition extends a base of another type";
    case kernel::StaticDefinitionCompositionIssueCode::
        BaseSchemaVersionMismatch:
        return "static Definition extends a base at another schema version";
    case kernel::StaticDefinitionCompositionIssueCode::BaseCycle:
        return "static Definition extends itself through a cycle";
    case kernel::StaticDefinitionCompositionIssueCode::BaseChainTooDeep:
        return "static Definition extends through too long a base chain";
    }
    return "static Definition composition failed";
}

// Flattens every collected draft, then declares the concrete results.
//
// Composition runs once, after the whole workspace has been read, so `extends`
// can name a base in any file without the outcome depending on which file came
// first. Abstract drafts never reach the Registry at all, which is what keeps a
// shared template out of every build that did not separately ask for it.
bool ComposeAndDeclareStaticDefinitions(
    const std::vector<kernel::StaticDefinitionDraft>& drafts,
    const std::vector<StaticDraftSite>& sites,
    kernel::StaticDefinitionRegistry& registry,
    const kernel::StaticDefinitionSchemaRegistry& schemas,
    parser::DiagnosticBag& diagnostics
)
{
    if (drafts.empty())
    {
        return true;
    }
    std::map<kernel::StaticDefinitionId, const StaticDraftSite*> siteById;
    for (std::size_t index = 0; index < drafts.size(); ++index)
    {
        siteById.emplace(drafts[index].definition.id, &sites[index]);
    }
    const auto reportAt = [&](
        kernel::StaticDefinitionId definition,
        std::string code,
        std::string message)
    {
        const auto site = siteById.find(definition);
        if (site == siteById.end() || site->second->file == nullptr)
        {
            diagnostics.Error(std::move(code), std::move(message));
            return;
        }
        diagnostics.Error(
            std::move(code),
            message + " ("
                + std::string(site->second->file->source->VirtualPath()) + ")",
            site->second->span
        );
    };

    std::vector<kernel::StaticDefinition> composed;
    kernel::StaticDefinitionCompositionReport compositionReport;
    if (!kernel::ComposeStaticDefinitions(
            drafts,
            composed,
            compositionReport))
    {
        for (const kernel::StaticDefinitionCompositionIssue& issue
            : compositionReport.issues)
        {
            reportAt(
                issue.definition,
                "dillen.authoring.static_definition_composition_failed",
                DescribeStaticCompositionIssue(issue.code)
            );
        }
        return false;
    }
    for (kernel::StaticDefinition& definition : composed)
    {
        const kernel::StaticDefinitionId id = definition.id;
        const std::string name = definition.canonicalName;
        const kernel::StaticDefinitionDeclareResult result =
            registry.Declare(std::move(definition), schemas);
        if (result != kernel::StaticDefinitionDeclareResult::Added)
        {
            reportAt(
                id,
                "dillen.authoring.static_definition_rejected",
                "Static Definition " + name + " was rejected: "
                    + DescribeStaticDeclareResult(result)
            );
        }
    }
    return !diagnostics.HasErrors();
}

void ReportRegisterFailure(
    parser::DiagnosticBag& diagnostics,
    std::string code,
    std::string label,
    const parser::ParsedFile& file,
    parser::SourceSpan span
)
{
    diagnostics.Error(
        std::move(code),
        std::move(label) + " could not be added to its Registry ("
            + std::string(file.source->VirtualPath()) + ")",
        span
    );
}

bool SameSelection(
    const SelectedRulesetVersion& selection,
    kernel::RulesetId id,
    std::string_view canonicalName,
    std::uint32_t version
)
{
    return selection.id == id
        && selection.canonicalName == canonicalName
        && selection.version == version;
}

// Checks what a Presentation Asset claims about the Ruleset.
//
// The asset's `kind` stays opaque -- nothing here knows what a panel is -- but
// its requirements are typed, and a claim like "this reads production_site's
// level" is answerable against the frozen catalog without knowing anything
// about user interfaces.
//
// Memo section 4.4.4 asks for exactly this: a Binding pointing at a Contract
// that does not exist must be refused at load time. Unchecked, the failure is
// far worse than a refusal -- the Package loads, the widget shows nothing, and
// the author has no way to tell which of their bindings is broken.
bool ValidatePresentationRequirements(
    const std::vector<presentation_contract::PresentationAsset>& assets,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::DiagnosticBag& diagnostics
)
{
    bool ok = true;
    for (const presentation_contract::PresentationAsset& asset : assets)
    {
        for (const presentation_contract::PresentationAssetRequirement& requirement
            : asset.requirements)
        {
            bool resolved = false;
            std::string what;
            switch (requirement.kind)
            {
            case presentation_contract::PresentationAssetRequirement::Kind::MechanismField:
            {
                const kernel::MechanismDefinitionId definition =
                    kernel::StableMechanismDefinitionId(
                        kernel::StableMechanismTypeId(requirement.primaryName),
                        requirement.secondaryName
                    );
                resolved = catalog.FindDefinition(definition) != nullptr
                    && catalog.ResolveDefinitionFieldSlot(
                        definition,
                        requirement.fieldName).has_value();
                what = "mechanism field " + requirement.primaryName + "/"
                    + requirement.secondaryName + "." + requirement.fieldName;
                break;
            }
            case presentation_contract::PresentationAssetRequirement::Kind::ComponentField:
                resolved = catalog.ResolveComponentFieldSlot(
                    kernel::StableComponentTypeId(requirement.primaryName),
                    requirement.version,
                    requirement.fieldName).has_value();
                what = "component field " + requirement.primaryName + "."
                    + requirement.fieldName;
                break;
            case presentation_contract::PresentationAssetRequirement::Kind::Capability:
                resolved = catalog.FindCapability(
                    kernel::StableCapabilityId(requirement.primaryName),
                    requirement.version) != nullptr;
                what = "capability " + requirement.primaryName;
                break;
            }
            if (!resolved)
            {
                diagnostics.Error(
                    "dillen.authoring.presentation_binding_unresolved",
                    "Presentation Asset '" + asset.canonicalName
                        + "' requires " + what
                        + ", which this Ruleset does not provide"
                );
                ok = false;
            }
        }
    }
    return ok;
}

std::string_view PackageRoleName(PackageRole role) noexcept
{
    switch (role)
    {
    case PackageRole::Unspecified: return "unspecified";
    case PackageRole::Contract: return "contract";
    case PackageRole::Mechanism: return "mechanism";
    case PackageRole::Content: return "content";
    case PackageRole::Presentation: return "presentation";
    }
    return "unspecified";
}

bool PackageRoleAllows(
    PackageRole role,
    parser::DefinitionTypeId type,
    bool native = false
)
{
    if (native || type == parser::kSourceLayoutDocumentType || type == kLuaDocumentType)
        return role == PackageRole::Unspecified || role == PackageRole::Content;
    if (type == kPackageManifestDocumentType)
    {
        return true;
    }
    switch (role)
    {
    case PackageRole::Unspecified:
        return true;
    case PackageRole::Contract:
        return type == kCapabilityContractDocumentType
            || type == kComponentSchemaDocumentType
            || type == kRelationSchemaDocumentType
            || type == kStaticDefinitionSchemaDocumentType;
    case PackageRole::Mechanism:
        return type == kMechanismTemplateDocumentType
            || type == kAlgorithmDescriptorDocumentType;
    case PackageRole::Content:
        return type == kMechanismDefinitionDocumentType
            || type == kMechanismSpawnDocumentType
            || type == kRulesetDocumentType
            || type == kEntityDefinitionDocumentType
            || type == kRelationDefinitionDocumentType
            // The bulk forms are Content, exactly like the single forms they
            // collapse. They declare no new kind of thing.
            || type == kEntityTableDocumentType
            || type == kRelationTableDocumentType
            || type == kSpawnTableDocumentType
            || type == kStaticDefinitionDocumentType
            || type == kStaticDefinitionTableDocumentType;
    case PackageRole::Presentation:
        // Presentation assets, and nothing else.
        //
        // A skin declares what it brings; it never declares a Mechanism, a
        // Definition or a Ruleset. That is what keeps it outside the
        // determinism closure by construction rather than by policy -- there
        // is no artifact it can own that the Package Lock would want.
        //
        // The asset form arrived with the map data it describes, not before
        // it. Inventing a raster or layout format against an imagined world
        // would have repeated the mistake this project has ruled against twice
        // (cancel_event by sequence, SetRole): syntax that can only be used
        // wrong is worse than a visible gap. The same rule governs every
        // future kind -- fonts, layouts, palettes -- each lands with the thing
        // it is meant to describe.
        return type == kPresentationAssetDocumentType;
    }
    return false;
}

}

AuthoringSession::AuthoringSession(AuthoringLaunchSelection selection)
    : selection_(std::move(selection)),
      runtimeData_(std::make_unique<AuthoringRuntimeData>())
{
}

bool AuthoringSession::Register(
    parser::TemplateRegistry& templates,
    parser::ParserRegistry& parsers,
    parser::Resolver& resolver
)
{
    if (!runtimeData_) return false;
    if (!connector::RegisterLanguageConnector(templates, parsers))
{
    return false;
}
    parser::ResolutionPassDescriptor declare;
    declare.id = kDeclarePass;
    declare.name = "dillen_authoring_declare";
    declare.phase = parser::ResolutionPhase::Declare;
    declare.priority = 0;
    declare.run = [this](
        parser::ParseWorkspace& workspace,
        parser::DiagnosticBag& diagnostics)
    {
        return Declare(workspace, diagnostics);
    };
    parser::ResolutionPassDescriptor resolve;
    resolve.id = kResolvePass;
    resolve.name = "dillen_authoring_resolve";
    resolve.phase = parser::ResolutionPhase::Resolve;
    resolve.priority = 0;
    resolve.run = [this](
        parser::ParseWorkspace& workspace,
        parser::DiagnosticBag& diagnostics)
    {
        return Resolve(workspace, diagnostics);
    };
    parser::ResolutionPassDescriptor compile;
    compile.id = kCompilePass;
    compile.name = "dillen_authoring_compile";
    compile.phase = parser::ResolutionPhase::Validate;
    compile.priority = 0;
    compile.run = [this](
        parser::ParseWorkspace& workspace,
        parser::DiagnosticBag& diagnostics)
    {
        return ValidateAndCompile(workspace, diagnostics);
    };
    return resolver.RegisterPass(std::move(declare))
        && resolver.RegisterPass(std::move(resolve))
        && resolver.RegisterPass(std::move(compile));
}

bool AuthoringSession::Declare(
    parser::ParseWorkspace& workspace,
    parser::DiagnosticBag& diagnostics
)
{
    if (!runtimeData_)
    {
        diagnostics.Error("dillen.authoring.runtime_data_released", "Authoring runtime data was already released");
        return false;
    }
    runtimeDataReady_ = false;
    runtimeData_->nativeCommands.clear();
    nativeSemanticCache_ = CreateNativeSemanticBindingCache();
    rootRulesets_.clear();
    extensionRulesets_.clear();
    allStaticDefinitionRulesets_.clear();
    initialWorldPrograms_.clear();
    initialEntityComponents_.clear();
    resolvedNativeLayouts_.clear();
    for (const parser::ParsedFile& file : workspace.files)
    {
        if (!file.result.success || file.catalog.disposition != parser::CatalogDisposition::Active) continue;
        const auto* layouts = file.result.artifact.As<std::vector<parser::NativeSourceBinding>>();
        if (layouts) resolvedNativeLayouts_.insert(resolvedNativeLayouts_.end(), layouts->begin(), layouts->end());
    }
    const auto libraryErrors = diagnostics.ErrorCount();
    if (!parser::ResolveNativeSourceOperators(resolvedNativeLayouts_, diagnostics))
    {
        if (diagnostics.ErrorCount() == libraryErrors)
            diagnostics.Error("source_layout.binding_registration_failed",
                "Algorithm/native operator library resolution failed without a more specific diagnostic");
        return false;
    }
    std::shared_ptr<const parser::NativeOperatorLibraries> effectLibraries;
    for (const auto& layout : resolvedNativeLayouts_)
    {
        const auto& operators = *layout.SharedOperators();
        if (!operators.empty())
        {
            effectLibraries = operators.front().effectLibraries;
            break;
        }
    }
    for (parser::ParsedFile& file : workspace.files)
    {
        if (!file.result.success
            || file.catalog.disposition
                != parser::CatalogDisposition::Active)
        {
            continue;
        }
        if (const MechanismTemplateDocument* document =
            GetDocument<MechanismTemplateDocument>(
                file,
                kMechanismTemplateDocumentType,
                diagnostics,
                "Mechanism Template"))
        {
            if (mechanismSchemas_.Register(document->value)
                != kernel::MechanismSchemaRegisterResult::Added)
            {
                ReportRegisterFailure(
                    diagnostics,
                    "dillen.authoring.mechanism_schema_rejected",
                    "Mechanism Template",
                    file,
                    document->declarationSpan
                );
            }
            continue;
        }
        if (const AlgorithmDescriptorDocument* document =
            GetDocument<AlgorithmDescriptorDocument>(
                file,
                kAlgorithmDescriptorDocumentType,
                diagnostics,
                "Algorithm Descriptor"))
        {
            auto& boundDocument = *file.result.artifact.As<AlgorithmDescriptorDocument>();
            if (!BindAlgorithmNativeEffects(boundDocument, effectLibraries, diagnostics,
                    nativeSemanticCache_.get())) return false;
            kernel::AlgorithmDescriptor descriptor = boundDocument.value;
            descriptor.source.sourceName = file.catalog.sourceLayerName;
            descriptor.source.virtualPath = std::string(
                file.source->VirtualPath()
            );
            descriptor.source.declarationSpan = document->declarationSpan;
            if (algorithms_.Register(std::move(descriptor))
                != kernel::AlgorithmRegisterResult::Added)
            {
                ReportRegisterFailure(
                    diagnostics,
                    "dillen.authoring.algorithm_rejected",
                    "Algorithm Descriptor",
                    file,
                    document->declarationSpan
                );
            }
            continue;
        }
        if (const RulesetDocument* document = GetDocument<RulesetDocument>(
                file,
                kRulesetDocumentType,
                diagnostics,
                "Ruleset"))
        {
            if (const auto* root = std::get_if<
                    kernel::RootRulesetDefinition>(&document->value))
            {
                rootRulesets_.push_back(*root);
                initialWorldPrograms_.emplace(root->ruleset.id, document->initialWorldPrograms);
                initialEntityComponents_.emplace(root->ruleset.id, document->initialEntityComponents);
                if (document->requireAllStaticDefinitions)
                    allStaticDefinitionRulesets_.insert(root->ruleset.id);
            }
            else
            {
                extensionRulesets_.push_back(std::get<
                    kernel::ExtensionRulesetDefinition>(document->value));
            }
            continue;
        }
        if (const ComponentSchemaDocument* document =
            GetDocument<ComponentSchemaDocument>(
                file,
                kComponentSchemaDocumentType,
                diagnostics,
                "Component Schema"))
        {
            if (componentSchemas_.Register(document->value)
                != kernel::ComponentSchemaRegisterResult::Added)
            {
                ReportRegisterFailure(
                    diagnostics,
                    "dillen.authoring.component_schema_rejected",
                    "Component Schema",
                    file,
                    document->declarationSpan
                );
            }
            continue;
        }
        if (const RelationSchemaDocument* document =
            GetDocument<RelationSchemaDocument>(
                file,
                kRelationSchemaDocumentType,
                diagnostics,
                "Relation Schema"))
        {
            if (relationSchemas_.Register(document->value)
                != kernel::RelationSchemaRegisterResult::Added)
            {
                ReportRegisterFailure(
                    diagnostics,
                    "dillen.authoring.relation_schema_rejected",
                    "Relation Schema",
                    file,
                    document->declarationSpan
                );
            }
            continue;
        }
        if (const PackageManifestDocument* document =
            GetDocument<PackageManifestDocument>(
                file,
                kPackageManifestDocumentType,
                diagnostics,
                "Package Manifest"))
        {
            if (packageManifests_.Register(document->value)
                != kernel::PackageManifestRegisterResult::Added)
            {
                ReportRegisterFailure(
                    diagnostics,
                    "dillen.authoring.package_manifest_rejected",
                    "Package Manifest",
                    file,
                    document->declarationSpan
                );
            }
            continue;
        }
        if (const CapabilityContractDocument* document =
            GetDocument<CapabilityContractDocument>(
                file,
                kCapabilityContractDocumentType,
                diagnostics,
                "Capability Contract"))
        {
            if (capabilityContracts_.Register(document->value)
                != kernel::CapabilityContractRegisterResult::Added)
            {
                ReportRegisterFailure(
                    diagnostics,
                    "dillen.authoring.capability_contract_rejected",
                    "Capability Contract",
                    file,
                    document->declarationSpan
                );
            }
            continue;
        }
        if (const StaticDefinitionSchemaDocument* document =
            GetDocument<StaticDefinitionSchemaDocument>(
                file,
                kStaticDefinitionSchemaDocumentType,
                diagnostics,
                "Static Definition Schema"))
        {
            if (staticDefinitionSchemas_.Register(document->value)
                != kernel::StaticDefinitionSchemaRegisterResult::Added)
            {
                ReportRegisterFailure(
                    diagnostics,
                    "dillen.authoring.static_definition_schema_rejected",
                    "Static Definition Schema",
                    file,
                    document->declarationSpan
                );
            }
        }
    }
    if (diagnostics.HasErrors())
    {
        return false;
    }
    mechanismSchemas_.Freeze();
    componentSchemas_.Freeze();
    relationSchemas_.Freeze();
    staticDefinitionSchemas_.Freeze();
    algorithms_.Freeze();
    capabilityContracts_.Freeze();
    packageManifests_.Freeze();
    return true;
}

bool AuthoringSession::Resolve(
    parser::ParseWorkspace& workspace,
    parser::DiagnosticBag& diagnostics
)
{
    std::vector<kernel::StaticDefinitionDraft> staticDrafts;
    std::vector<StaticDraftSite> staticDraftSites;
    struct NativeDraftOrder
    {
        std::size_t draftIndex = 0;
        std::string source;
        std::pair<std::size_t, std::size_t> position;
    };
    std::map<kernel::StaticDefinitionId, NativeDraftOrder> nativeDraftOrders;
    std::map<std::string, const parser::NativeSourceDocument*> nativeDocuments;
    std::map<std::string, std::string> nativeDocumentLayers;
    for (const auto& file : workspace.files)
    {
        if (!file.result.success || file.catalog.disposition != parser::CatalogDisposition::Active) continue;
        const auto* document = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        if (document && *document)
        {
            nativeDocuments.emplace(parser::FileCatalog::NormalizeVirtualPath(file.source->VirtualPath()), document->get());
            nativeDocumentLayers.emplace(parser::FileCatalog::NormalizeVirtualPath(file.source->VirtualPath()), file.catalog.sourceLayerName);
        }
    }
    std::map<std::string, std::map<std::string, std::size_t>> nativeFileOrders;
    struct SeriesEntry
    {
        std::string filename;
        std::string path;
        std::size_t offset;
        std::size_t draft;
        std::string field;
    };
    using Series = std::pair<std::string, kernel::StaticDefinitionTypeId>;
    std::map<Series, std::vector<SeriesEntry>> ordinalSeries;
    for (const parser::ParsedFile& file : workspace.files)
    {
        if (!file.result.success
            || file.catalog.disposition
                != parser::CatalogDisposition::Active)
        {
            continue;
        }
        // Static Definitions are not declared here. `extends` may name a base
        // in any file, so composition cannot begin until every source has been
        // read -- declaring as we go would make the result depend on which
        // file the workspace happened to reach first. Drafts are collected
        // now and composed once, below.
        const auto* native = file.result.artifact.As<
            std::shared_ptr<parser::NativeSourceDocument>>();
        if (native && *native && !(*native)->definitionLayouts.empty())
        {
            std::vector<BoundNativeDefinition> bound;
            if (!BindNativeDefinitions(**native, staticDefinitionSchemas_,
                    bound, diagnostics, &nativeDocuments)) return false;
            for (auto& item : bound)
            {
                if (!item.importedDocumentPath.empty())
                {
                    const auto layer = nativeDocumentLayers.find(item.importedDocumentPath);
                    if (layer == nativeDocumentLayers.end() || layer->second != file.catalog.sourceLayerName)
                    {
                        diagnostics.Error("native_definition.document_external",
                            "referenced static document must belong to the same Content Package", item.sourceSpan);
                        return false;
                    }
                }
                ApplyStaticDefinitionSource(item.draft, file, item.sourceSpan);
                if (!item.replacementOrderSource.empty())
                {
                    const auto source = parser::FileCatalog::NormalizeVirtualPath(item.replacementOrderSource);
                    const auto sourceLayer = nativeDocumentLayers.find(source);
                    if (sourceLayer != nativeDocumentLayers.end() && sourceLayer->second != file.catalog.sourceLayerName)
                    {
                        diagnostics.Error("native_definition.order_source_external",
                            "static file-order source must belong to the same Content Package", item.sourceSpan);
                        return false;
                    }
                    auto order = nativeFileOrders.find(source);
                    if (order == nativeFileOrders.end())
                    {
                        const auto document = nativeDocuments.find(source);
                        if (document == nativeDocuments.end() || !document->second->structured)
                        {
                            diagnostics.Error("native_definition.order_source_missing",
                                "explicit static file-order source is not loaded: " + source, item.sourceSpan);
                            return false;
                        }
                        std::map<std::string, std::size_t> positions;
                        for (const auto& entry : document->second->syntax.root.entries)
                        {
                            if (!entry.key || !entry.relation
                                || *entry.relation != syntax::RelationOperator::Assign
                                || !entry.value || entry.value->kind != syntax::NodeKind::Scalar)
                            {
                                diagnostics.Error("native_definition.order_source_invalid",
                                    "file-order source requires named scalar paths", parser::ConvertSyntaxSpan(entry.span));
                                return false;
                            }
                            const auto& token = entry.value->scalar;
                            const std::string pathText = token.kind == syntax::TokenKind::QuotedString
                                ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
                            const std::filesystem::path relative(pathText);
                            if (relative.empty() || relative.is_absolute() || relative.has_root_name()
                                || std::find(relative.begin(), relative.end(), std::filesystem::path("..")) != relative.end())
                            {
                                diagnostics.Error("native_definition.order_source_invalid",
                                    "file-order paths must stay within their declared source", parser::ConvertSyntaxSpan(entry.span));
                                return false;
                            }
                            const auto path = parser::FileCatalog::NormalizeVirtualPath(
                                (std::filesystem::path(source).parent_path() / relative).generic_string());
                            positions.emplace(path, positions.size());
                        }
                        order = nativeFileOrders.emplace(source, std::move(positions)).first;
                    }
                    const auto position = order->second.find(parser::FileCatalog::NormalizeVirtualPath(file.source->VirtualPath()));
                    if (position == order->second.end())
                    {
                        diagnostics.Error("native_definition.order_file_missing",
                            "static source file is not declared by its file-order source", item.sourceSpan);
                        return false;
                    }
                    NativeDraftOrder candidate{staticDrafts.size(), source,
                        {position->second, item.sourceSpan.begin.offset}};
                    const auto previous = nativeDraftOrders.find(item.draft.definition.id);
                    if (previous != nativeDraftOrders.end())
                    {
                        if (previous->second.source != source)
                        {
                            diagnostics.Error("native_definition.order_conflict",
                                "duplicate static identities disagree about file-order source", item.sourceSpan);
                            return false;
                        }
                        if (candidate.position == previous->second.position)
                        {
                            diagnostics.Error("native_definition.order_ambiguous",
                                "duplicate static declarations have the same explicit position", item.sourceSpan);
                            return false;
                        }
                        if (candidate.position > previous->second.position)
                        {
                            staticDrafts[previous->second.draftIndex] = std::move(item.draft);
                            staticDraftSites[previous->second.draftIndex] = {&file, item.sourceSpan};
                            previous->second.position = candidate.position;
                        }
                        continue;
                    }
                    nativeDraftOrders.emplace(item.draft.definition.id, std::move(candidate));
                }
                if (!item.seriesOrdinalField.empty())
                {
                    const auto& path = file.source->VirtualPath();
                    const auto filename = file.catalog.physicalPath.empty()
                        ? std::filesystem::u8path(path).filename() : file.catalog.physicalPath.filename();
                    const auto bytes = filename.generic_u8string();
                    ordinalSeries[{(*native)->bindingName, item.draft.definition.type}].push_back({
                        std::string(bytes.begin(), bytes.end()), std::string(path), item.sourceSpan.begin.offset,
                        staticDrafts.size(), std::move(item.seriesOrdinalField)});
                }
                staticDrafts.push_back(std::move(item.draft));
                staticDraftSites.push_back({&file, item.sourceSpan});
            }
        }
        const StaticDefinitionDocument* staticDocument =
            GetDocument<StaticDefinitionDocument>(
                file,
                kStaticDefinitionDocumentType,
                diagnostics,
                "Static Definition"
            );
        if (staticDocument != nullptr)
        {
            kernel::StaticDefinitionDraft draft = staticDocument->value;
            ApplyStaticDefinitionSource(
                draft,
                file,
                staticDocument->declarationSpan
            );
            staticDrafts.push_back(std::move(draft));
            staticDraftSites.push_back({
                &file,
                staticDocument->declarationSpan
            });
            continue;
        }
        const StaticDefinitionTableDocument* staticTable =
            GetDocument<StaticDefinitionTableDocument>(
                file,
                kStaticDefinitionTableDocumentType,
                diagnostics,
                "Static Definition Table"
            );
        if (staticTable != nullptr)
        {
            for (const kernel::StaticDefinitionDraft& row : staticTable->value)
            {
                kernel::StaticDefinitionDraft draft = row;
                ApplyStaticDefinitionSource(
                    draft,
                    file,
                    staticTable->declarationSpan
                );
                staticDrafts.push_back(std::move(draft));
                staticDraftSites.push_back({
                    &file,
                    staticTable->declarationSpan
                });
            }
            continue;
        }
        const MechanismDefinitionDocument* document =
            GetDocument<MechanismDefinitionDocument>(
                file,
                kMechanismDefinitionDocumentType,
                diagnostics,
                "Mechanism Definition"
            );
        if (document != nullptr)
        {
            kernel::MechanismDefinition definition = document->value;
            definition.source.sourceName = file.catalog.sourceLayerName;
            definition.source.virtualPath = std::string(
                file.source->VirtualPath()
            );
            definition.source.line = document->declarationSpan.begin.line;
            definition.source.column = document->declarationSpan.begin.column;
            if (mechanismDefinitions_.Declare(
                    std::move(definition),
                    mechanismSchemas_,
                    algorithms_)
                != kernel::MechanismDefinitionDeclareResult::Added)
            {
                ReportRegisterFailure(
                    diagnostics,
                    "dillen.authoring.definition_rejected",
                    "Mechanism Definition",
                    file,
                    document->declarationSpan
                );
            }
            continue;
        }
        // A table declares the same objects the single form does, one after
        // another. It gets its own branch rather than being expanded earlier
        // because the source attribution is per-file, and a table's rows all
        // share the file they came from.
        if (file.result.artifact.type == kEntityTableDocumentType)
        {
            const EntityTableDocument* table =
                GetDocument<EntityTableDocument>(
                    file,
                    kEntityTableDocumentType,
                    diagnostics,
                    "Entity Table"
                );
            if (table == nullptr)
            {
                continue;
            }
            if (table->staticSource) continue;
            for (const kernel::EntityDefinition& row : table->value)
            {
                kernel::EntityDefinition entity = row;
                entity.source.sourceName = file.catalog.sourceLayerName;
                entity.source.virtualPath =
                    std::string(file.source->VirtualPath());
                entity.source.line = table->declarationSpan.begin.line;
                entity.source.column = table->declarationSpan.begin.column;
                if (entityDefinitions_.Declare(
                        std::move(entity),
                        componentSchemas_)
                    != kernel::EntityDefinitionDeclareResult::Added)
                {
                    ReportRegisterFailure(
                        diagnostics,
                        "dillen.authoring.entity_definition_rejected",
                        "Entity Table row '" + row.canonicalName + "'",
                        file,
                        table->declarationSpan
                    );
                    break;
                }
            }
            continue;
        }
        const EntityDefinitionDocument* entityDocument =
            GetDocument<EntityDefinitionDocument>(
                file,
                kEntityDefinitionDocumentType,
                diagnostics,
                "Entity Definition"
            );
        if (entityDocument == nullptr)
        {
            continue;
        }
        kernel::EntityDefinition entity = entityDocument->value;
        entity.source.sourceName = file.catalog.sourceLayerName;
        entity.source.virtualPath = std::string(file.source->VirtualPath());
        entity.source.line = entityDocument->declarationSpan.begin.line;
        entity.source.column = entityDocument->declarationSpan.begin.column;
        if (entityDefinitions_.Declare(
                std::move(entity),
                componentSchemas_)
            != kernel::EntityDefinitionDeclareResult::Added)
        {
            ReportRegisterFailure(
                diagnostics,
                "dillen.authoring.entity_definition_rejected",
                "Entity Definition",
                file,
                entityDocument->declarationSpan
            );
        }
    }
    if (diagnostics.HasErrors())
    {
        return false;
    }
    for (auto& series : ordinalSeries)
    {
        auto& entries = series.second;
        std::sort(entries.begin(), entries.end(), [](const SeriesEntry& left, const SeriesEntry& right)
        {
            return std::tie(left.filename, left.path, left.offset, left.draft)
                < std::tie(right.filename, right.path, right.offset, right.draft);
        });
        std::int64_t ordinal = 0;
        for (const auto& entry : entries)
            staticDrafts[entry.draft].definition.fields.insert_or_assign(
                entry.field, kernel::MechanismValue(ordinal++));
    }
    // Every source has now been read, so `extends` can be resolved without the
    // result depending on file order. This has to happen before the Freeze
    // below, which is what closes the Registry to further Definitions.
    if (!ComposeAndDeclareStaticDefinitions(
            staticDrafts,
            staticDraftSites,
            runtimeData_->staticDefinitions,
            staticDefinitionSchemas_,
            diagnostics))
    {
        return false;
    }
    kernel::StaticDefinitionFreezeReport staticFreezeReport;
    if (!runtimeData_->staticDefinitions.Freeze(staticFreezeReport))
    {
        for (const kernel::StaticDefinitionFreezeIssue& issue
            : staticFreezeReport.issues)
        {
            const auto site = std::find_if(staticDrafts.begin(), staticDrafts.end(),
                [&issue](const auto& draft) { return draft.definition.id == issue.definition; });
            const auto span = site == staticDrafts.end() ? parser::SourceSpan{}
                : staticDraftSites[static_cast<std::size_t>(site - staticDrafts.begin())].span;
            diagnostics.Error(
                issue.code
                        == kernel::StaticDefinitionFreezeIssueCode::
                            ReferenceMissing
                    ? "dillen.authoring.static_definition_reference_missing"
                    : "dillen.authoring.static_definition_reference_type_mismatch",
                "Static Definition reference could not be resolved at "
                    + issue.fieldPath,
                span
            );
        }
        return false;
    }
    std::map<std::string, const PackageManifestDocument*> entitySourcePackages;
    for (const auto& file : workspace.files)
        if (file.result.success && file.catalog.disposition == parser::CatalogDisposition::Active)
            if (const auto* manifest = file.result.artifact.As<PackageManifestDocument>())
                entitySourcePackages.emplace(file.catalog.sourceLayerName, manifest);
    for (const auto& file : workspace.files)
    {
        if (!file.result.success || file.catalog.disposition != parser::CatalogDisposition::Active
            || file.result.artifact.type != kEntityTableDocumentType) continue;
        const auto* table = file.result.artifact.As<EntityTableDocument>();
        if (!table || !table->staticSource) continue;
        const auto& binding = *table->staticSource;
        const auto sourcePackage = kernel::StablePackageId(binding.staticPackageName);
        const auto owning = entitySourcePackages.find(file.catalog.sourceLayerName);
        if (owning == entitySourcePackages.end()
            || (owning->second->value.id != sourcePackage
                && std::none_of(owning->second->value.dependencies.begin(), owning->second->value.dependencies.end(),
                    [sourcePackage](const auto& dependency) { return dependency.package == sourcePackage && dependency.required; })))
        {
            diagnostics.Error("dillen.authoring.static_entity_source_dependency", "static Entity source Package must be explicitly required", binding.sourceSpan);
            return false;
        }
        std::vector<const kernel::StaticDefinition*> definitions;
        const auto staticType = kernel::StableStaticDefinitionTypeId(binding.staticTypeName);
        for (const auto& definition : runtimeData_->staticDefinitions.All())
        {
            const auto source = entitySourcePackages.find(definition.source.sourceName);
            if (definition.type == staticType && source != entitySourcePackages.end()
                && source->second->value.id == sourcePackage) definitions.push_back(&definition);
        }
        if (!staticDefinitionSchemas_.Find(staticType, binding.staticSchemaVersion))
        {
            diagnostics.Error("dillen.authoring.static_entity_source_schema", "static Entity source Schema is absent", binding.sourceSpan);
            return false;
        }
        const auto& schema = *staticDefinitionSchemas_.Find(staticType, binding.staticSchemaVersion);
        if (std::none_of(schema.fields.begin(), schema.fields.end(), [&binding](const auto& field)
                { return field.name == binding.identityField
                    && (field.value.kind == kernel::MechanismValueKind::String || field.value.kind == kernel::MechanismValueKind::Integer); }))
        {
            diagnostics.Error("dillen.authoring.static_entity_source_schema", "static Entity identity is not declared String or Integer", binding.sourceSpan);
            return false;
        }
        std::vector<kernel::EntityDefinition> entities;
        if (!BindStaticEntityTable(binding, definitions, schema, componentSchemas_, entities, diagnostics)) return false;
        for (auto& entity : entities)
        {
            entity.source.sourceName = file.catalog.sourceLayerName;
            entity.source.virtualPath = std::string(file.source->VirtualPath());
            entity.source.line = binding.sourceSpan.begin.line;
            entity.source.column = binding.sourceSpan.begin.column;
            if (entityDefinitions_.Declare(std::move(entity), componentSchemas_) != kernel::EntityDefinitionDeclareResult::Added)
            {
                ReportRegisterFailure(diagnostics, "dillen.authoring.entity_definition_rejected", "static Entity table row", file, binding.sourceSpan);
                return false;
            }
        }
    }
    std::vector<NativeAssemblySource> assemblySources;
    std::vector<NativeAssemblyDeclaration> assemblyDeclarations;
    for (const auto& file : workspace.files)
    {
        if (!file.result.success || file.catalog.disposition != parser::CatalogDisposition::Active) continue;
        const auto* document = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        if (document && *document) assemblySources.push_back({file.catalog.sourceLayerName, *document});
        const auto* bindings = file.result.artifact.As<std::vector<parser::NativeSourceBinding>>();
        if (bindings)
            for (const auto& binding : *bindings)
                if (binding.assembly) assemblyDeclarations.push_back({file.catalog.sourceLayerName, binding.name, *binding.assembly});
    }
    if (!DeclareNativeAssemblies(assemblySources, assemblyDeclarations, componentSchemas_, entityDefinitions_, nativeAssemblies_, diagnostics)) return false;
    const auto attachments = initialEntityComponents_.find(selection_.root.id);
    if (attachments != initialEntityComponents_.end() && !attachments->second.empty())
    {
        std::vector<std::size_t> matches(attachments->second.size(), 0);
        kernel::EntityDefinitionRegistry assembled;
        for (const auto& original : entityDefinitions_.All())
        {
            auto entity = original;
            const auto owner = entitySourcePackages.find(entity.source.sourceName);
            for (std::size_t index = 0; index < attachments->second.size(); ++index)
            {
                const auto& attachment = attachments->second[index];
                if (entity.type != kernel::StableEntityTypeId(attachment.entityTypeName)
                    || owner == entitySourcePackages.end()
                    || owner->second->value.id != kernel::StablePackageId(attachment.sourcePackageName)) continue;
                const auto type = kernel::StableComponentTypeId(attachment.componentName);
                if (!componentSchemas_.Find(type, attachment.schemaVersion)
                    || std::any_of(entity.components.begin(), entity.components.end(),
                        [type](const auto& component) { return component.type == type; }))
                {
                    diagnostics.Error("dillen.authoring.initial_entity_component_invalid",
                        "initial component attachment names a missing Schema or an already attached Component", attachment.sourceSpan);
                    return false;
                }
                kernel::EntityComponentDefinition component;
                component.type = type;
                component.schemaVersion = attachment.schemaVersion;
                entity.components.push_back(std::move(component));
                ++matches[index];
            }
            if (assembled.Declare(std::move(entity), componentSchemas_) != kernel::EntityDefinitionDeclareResult::Added)
            {
                diagnostics.Error("dillen.authoring.initial_entity_component_invalid",
                    "initial Component requires valid Schema defaults for every required field", attachments->second.front().sourceSpan);
                return false;
            }
        }
        for (std::size_t index = 0; index < matches.size(); ++index)
            if (matches[index] == 0)
            {
                diagnostics.Error("dillen.authoring.initial_entity_component_invalid",
                    "initial component attachment matched no Entity in its explicit source Package", attachments->second[index].sourceSpan);
                return false;
            }
        entityDefinitions_ = std::move(assembled);
    }
    mechanismDefinitions_.Freeze();
    entityDefinitions_.Freeze();

    for (const parser::ParsedFile& file : workspace.files)
    {
        if (!file.result.success
            || file.catalog.disposition
                != parser::CatalogDisposition::Active)
        {
            continue;
        }
        if (file.result.artifact.type == kSpawnTableDocumentType)
        {
            const SpawnTableDocument* table =
                GetDocument<SpawnTableDocument>(
                    file,
                    kSpawnTableDocumentType,
                    diagnostics,
                    "Spawn Table"
                );
            if (table == nullptr)
            {
                continue;
            }
            for (const kernel::MechanismSpawnDefinition& row : table->value)
            {
                kernel::MechanismSpawnDefinition spawn = row;
                spawn.source.sourceName = file.catalog.sourceLayerName;
                spawn.source.virtualPath =
                    std::string(file.source->VirtualPath());
                spawn.source.line = table->declarationSpan.begin.line;
                spawn.source.column = table->declarationSpan.begin.column;
                if (mechanismSpawns_.Declare(
                        std::move(spawn),
                        mechanismDefinitions_,
                        mechanismSchemas_)
                    != kernel::MechanismSpawnDeclareResult::Added)
                {
                    ReportRegisterFailure(
                        diagnostics,
                        "dillen.authoring.spawn_rejected",
                        "Spawn Table row '" + row.canonicalName + "'",
                        file,
                        table->declarationSpan
                    );
                    break;
                }
            }
            continue;
        }
        const MechanismSpawnDocument* document =
            GetDocument<MechanismSpawnDocument>(
                file,
                kMechanismSpawnDocumentType,
                diagnostics,
                "Mechanism Spawn"
            );
        if (document != nullptr)
        {
            kernel::MechanismSpawnDefinition spawn = document->value;
            spawn.source.sourceName = file.catalog.sourceLayerName;
            spawn.source.virtualPath = std::string(file.source->VirtualPath());
            spawn.source.line = document->declarationSpan.begin.line;
            spawn.source.column = document->declarationSpan.begin.column;
            if (mechanismSpawns_.Declare(
                    std::move(spawn),
                    mechanismDefinitions_,
                    mechanismSchemas_)
                != kernel::MechanismSpawnDeclareResult::Added)
            {
                ReportRegisterFailure(
                    diagnostics,
                    "dillen.authoring.spawn_rejected",
                    "Mechanism Spawn",
                    file,
                    document->declarationSpan
                );
            }
            continue;
        }
        if (file.result.artifact.type == kRelationTableDocumentType)
        {
            const RelationTableDocument* table =
                GetDocument<RelationTableDocument>(
                    file,
                    kRelationTableDocumentType,
                    diagnostics,
                    "Relation Table"
                );
            if (table == nullptr)
            {
                continue;
            }
            auto rows = table->value;
            if (table->staticSource)
            {
                const auto& binding = *table->staticSource;
                const auto package = kernel::StablePackageId(binding.staticPackageName);
                const auto owning = entitySourcePackages.find(file.catalog.sourceLayerName);
                const auto type = kernel::StableStaticDefinitionTypeId(binding.staticTypeName);
                const auto* schema = staticDefinitionSchemas_.Find(type, binding.staticSchemaVersion);
                if (!schema || owning == entitySourcePackages.end()
                    || (owning->second->value.id != package
                        && std::none_of(owning->second->value.dependencies.begin(), owning->second->value.dependencies.end(),
                            [package](const auto& dependency) { return dependency.package == package && dependency.required; })))
                {
                    diagnostics.Error("dillen.authoring.static_relation_invalid",
                        "static Relation source Schema is missing or source Package is not explicitly required", binding.sourceSpan);
                    return false;
                }
                std::vector<const kernel::StaticDefinition*> definitions;
                for (const auto& definition : runtimeData_->staticDefinitions.All())
                {
                    const auto source = entitySourcePackages.find(definition.source.sourceName);
                    if (definition.type == type && source != entitySourcePackages.end()
                        && source->second->value.id == package) definitions.push_back(&definition);
                }
                if (!BindStaticRelationTable(binding, definitions, *schema, rows, diagnostics)) return false;
            }
            for (const kernel::RelationDefinition& row : rows)
            {
                kernel::RelationDefinition relation = row;
                relation.origin.sourceName = file.catalog.sourceLayerName;
                relation.origin.virtualPath =
                    std::string(file.source->VirtualPath());
                relation.origin.line = table->declarationSpan.begin.line;
                relation.origin.column = table->declarationSpan.begin.column;
                if (relationDefinitions_.Declare(
                        std::move(relation),
                        relationSchemas_,
                        entityDefinitions_)
                    != kernel::RelationDefinitionDeclareResult::Added)
                {
                    ReportRegisterFailure(
                        diagnostics,
                        "dillen.authoring.relation_definition_rejected",
                        "Relation Table row '" + row.canonicalName + "'",
                        file,
                        table->declarationSpan
                    );
                    break;
                }
            }
            continue;
        }
        const RelationDefinitionDocument* relationDocument =
            GetDocument<RelationDefinitionDocument>(
                file,
                kRelationDefinitionDocumentType,
                diagnostics,
                "Relation Definition"
            );
        if (relationDocument == nullptr)
        {
            continue;
        }
        kernel::RelationDefinition relation = relationDocument->value;
        relation.origin.sourceName = file.catalog.sourceLayerName;
        relation.origin.virtualPath = std::string(file.source->VirtualPath());
        relation.origin.line = relationDocument->declarationSpan.begin.line;
        relation.origin.column = relationDocument->declarationSpan.begin.column;
        if (relationDefinitions_.Declare(
                std::move(relation),
                relationSchemas_,
                entityDefinitions_)
            != kernel::RelationDefinitionDeclareResult::Added)
        {
            ReportRegisterFailure(
                diagnostics,
                "dillen.authoring.relation_definition_rejected",
                "Relation Definition",
                file,
                relationDocument->declarationSpan
            );
        }
    }
    if (diagnostics.HasErrors())
    {
        return false;
    }
    mechanismSpawns_.Freeze();
    relationDefinitions_.Freeze();

    const auto root = std::find_if(
        rootRulesets_.begin(),
        rootRulesets_.end(),
        [this](const kernel::RootRulesetDefinition& candidate)
        {
            return SameSelection(
                selection_.root,
                candidate.ruleset.id,
                candidate.ruleset.canonicalName,
                candidate.ruleset.version
            );
        }
    );
    if (root == rootRulesets_.end())
    {
        diagnostics.Error(
            "dillen.authoring.root_ruleset_missing",
            "selected Root Ruleset was not found in external authoring sources"
        );
        return false;
    }

    std::set<kernel::RulesetId> selectedIds;
    std::vector<kernel::ExtensionRulesetDefinition> selectedExtensions;
    for (const SelectedRulesetVersion& selection : selection_.extensions)
    {
        if (!selection.id
            || selection.version == 0
            || selection.id
                != kernel::StableRulesetId(selection.canonicalName)
            || !selectedIds.emplace(selection.id).second)
        {
            diagnostics.Error(
                "dillen.authoring.extension_selection_invalid",
                "Extension Ruleset selection is invalid or duplicated"
            );
            continue;
        }
        const auto extension = std::find_if(
            extensionRulesets_.begin(),
            extensionRulesets_.end(),
            [&selection](
                const kernel::ExtensionRulesetDefinition& candidate)
            {
                return SameSelection(
                    selection,
                    candidate.id,
                    candidate.canonicalName,
                    candidate.version
                );
            }
        );
        if (extension == extensionRulesets_.end())
        {
            diagnostics.Error(
                "dillen.authoring.extension_ruleset_missing",
                "selected Extension Ruleset was not found: "
                    + selection.canonicalName
            );
            continue;
        }
        selectedExtensions.push_back(*extension);
    }
    if (diagnostics.HasErrors())
    {
        return false;
    }

    kernel::RulesetCompositionReport compositionReport;
    if (!kernel::RulesetComposer{}.Compose(
            *root,
            std::move(selectedExtensions),
            composedRuleset_,
            compositionReport))
    {
        for (const kernel::RulesetCompositionIssue& issue
            : compositionReport.issues)
        {
            diagnostics.Error(
                "dillen.authoring.ruleset_composition_failed",
                issue.subject + ": " + issue.message
            );
        }
        return false;
    }
    composed_ = true;
    return true;
}

bool AuthoringSession::ValidateAndCompile(
    parser::ParseWorkspace& workspace,
    parser::DiagnosticBag& diagnostics
)
{
    if (!composed_)
    {
        diagnostics.Fatal(
            "dillen.authoring.ruleset_not_composed",
            "Runtime compilation requires a composed Ruleset"
        );
        return false;
    }
    struct SourceLayerBinding
    {
        const kernel::PackageManifest* manifest = nullptr;
        PackageRole role = PackageRole::Unspecified;
        std::vector<const parser::ParsedFile*> files;
    };
    std::map<std::string, SourceLayerBinding> sourceLayers;
    for (parser::ParsedFile& file : workspace.files)
    {
        if (!file.result.success
            || file.catalog.disposition
                != parser::CatalogDisposition::Active)
        {
            continue;
        }
        SourceLayerBinding& layer = sourceLayers[
            file.catalog.sourceLayerName
        ];
        if (auto* script = file.result.artifact.As<frontend::LuaDocument>())
        {
            if (!runtimeData_->luaModules.emplace(file.catalog.virtualPath, std::move(script->bytecode)).second)
                diagnostics.Error("dillen.authoring.lua_duplicate", "Duplicate Lua path: " + file.catalog.virtualPath);
        }
        layer.files.push_back(&file);
        if (file.result.artifact.type != kPackageManifestDocumentType)
        {
            continue;
        }
        const PackageManifestDocument* document =
            file.result.artifact.As<PackageManifestDocument>();
        if (document == nullptr || layer.manifest != nullptr)
        {
            diagnostics.Error(
                "dillen.authoring.package_source_ambiguous",
                "each Source Layer must contain exactly one Package Manifest: "
                    + file.catalog.sourceLayerName
            );
            continue;
        }
        layer.manifest = &document->value;
        layer.role = document->role;
    }
    for (const auto& layerEntry : sourceLayers)
    {
        const std::string& layerName = layerEntry.first;
        const SourceLayerBinding& layer = layerEntry.second;
        if (layer.manifest == nullptr)
        {
            diagnostics.Error(
                "dillen.authoring.package_source_missing",
                "Source Layer has no Package Manifest: " + layerName
            );
            continue;
        }
        if (selection_.requireExplicitPackageRoles
            && layer.role == PackageRole::Unspecified)
        {
            diagnostics.Error(
                "dillen.authoring.package_role_required",
                "Source Layer Package must declare an explicit role: "
                    + layerName
            );
            continue;
        }
        for (const parser::ParsedFile* file : layer.files)
        {
            if (!PackageRoleAllows(
                    layer.role,
                    file->result.artifact.type,
                    file->result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>() != nullptr))
            {
                diagnostics.Error(
                    "dillen.authoring.package_role_violation",
                    "Package role '"
                        + std::string(PackageRoleName(layer.role))
                        + "' cannot own source "
                        + file->catalog.virtualPath
                );
            }
            // A Mechanism Package may not name a concrete Entity Definition.
            //
            // The role check above is about file kinds; this is about what is
            // written inside them. A Mechanism Package declares dependencies
            // only on Contract Packages, and Contract Packages declare
            // schemas, not entities. So an Entity Definition name appearing in
            // a Mechanism algorithm is by construction a name the Package
            // never declared a dependency on -- a hidden coupling to whatever
            // Content happens to be loaded, and exactly the hard-coded game
            // element the layering exists to prevent.
            //
            // This is not hypothetical: the first computed set_component_field
            // written into this repository named `dillen.demo05.alvara`
            // directly, and nothing complained. Every gate passed. The
            // replaceable-Package promise was quietly false until this check
            // existed.
            //
            // The supported way to reach an Entity is a role slot, which
            // Content binds and the Mechanism only knows by name.
            if (layer.role != PackageRole::Mechanism)
            {
                continue;
            }
            const AlgorithmDescriptorDocument* algorithm =
                file->result.artifact.type == kAlgorithmDescriptorDocumentType
                ? file->result.artifact.As<AlgorithmDescriptorDocument>()
                : nullptr;
            if (algorithm == nullptr)
            {
                continue;
            }
            const auto reportEntityName = [&](const std::string& what)
            {
                diagnostics.Error(
                    "dillen.authoring.package_entity_reference_violation",
                    "Mechanism Package '" + layer.manifest->canonicalName
                        + "' names a concrete Entity Definition in "
                        + file->catalog.virtualPath + " (" + what
                        + "); a Mechanism Package may only reach Entities "
                          "through a role slot"
                );
            };
            const auto inspect =
                [&](const kernel::AlgorithmInstructionDefinition& instruction)
            {
                switch (instruction.kind)
                {
                case kernel::AlgorithmInstructionKind::CreateEntity:
                    reportEntityName("create_entity");
                    break;
                case kernel::AlgorithmInstructionKind::SetComponentField:
                case kernel::AlgorithmInstructionKind::
                    SetComponentFieldComputed:
                    reportEntityName("set_component_field owner");
                    break;
                case kernel::AlgorithmInstructionKind::AddRelation:
                    reportEntityName("add_relation endpoint");
                    break;
                default:
                    break;
                }
            };
            for (const auto& stage : algorithm->value.program.stages)
            {
                for (const kernel::AlgorithmInstructionDefinition& instruction
                    : stage.second)
                {
                    inspect(instruction);
                }
            }
            for (const auto& stage : algorithm->value.script.stages)
            {
                for (const kernel::ControlledScriptInstructionDefinition&
                    instruction : stage.second)
                {
                    if (instruction.kind
                        == kernel::ControlledScriptInstructionKind::Transact)
                    {
                        inspect(instruction.action);
                    }
                }
            }
        }
        std::vector<kernel::PackageContentSource> contentSources;
        for (const parser::ParsedFile* file : layer.files)
        {
            if (file->result.artifact.type
                == kPackageManifestDocumentType)
            {
                continue;
            }
            contentSources.push_back({
                file->catalog.virtualPath,
                file->source->Bytes()
            });
        }
        const std::string actualDigest =
            kernel::ComputePackageContentDigest(std::move(contentSources));
        if (actualDigest != layer.manifest->contentDigest)
        {
            diagnostics.Error(
                "dillen.authoring.package_content_digest_mismatch",
                "Package content_digest does not match Source Layer "
                    + layerName + "; expected " + actualDigest
            );
        }
    }
    std::map<kernel::PackageId, PackageRole> packageRoles;
    for (const auto& layerEntry : sourceLayers)
    {
        const kernel::PackageManifest* manifest = layerEntry.second.manifest;
        if (manifest != nullptr)
        {
            packageRoles.emplace(manifest->id, layerEntry.second.role);
        }
    }
    for (const auto& layerEntry : sourceLayers)
    {
        const kernel::PackageManifest* manifest = layerEntry.second.manifest;
        if (manifest == nullptr)
        {
            continue;
        }
        const PackageRole role = layerEntry.second.role;
        if (role == PackageRole::Mechanism)
        {
            for (const kernel::PackageDependency& dependency
                : manifest->dependencies)
            {
                const auto target = packageRoles.find(dependency.package);
                if (target != packageRoles.end()
                    && target->second != PackageRole::Unspecified
                    && target->second != PackageRole::Contract)
                {
                    diagnostics.Error(
                        "dillen.authoring.package_dependency_role_violation",
                        "Mechanism Package '" + manifest->canonicalName
                            + "' may depend only on Contract Packages; '"
                            + dependency.canonicalName + "' has role '"
                            + std::string(PackageRoleName(target->second))
                            + "'"
                    );
                }
            }
        }
        // Symmetric half: a Presentation Package may not declare
        // dependencies either.
        //
        // Being outside the closure means its dependencies would never be
        // resolved -- nothing requires it, so nothing walks its graph. A
        // declaration that silently does nothing is worse than a refusal: a
        // skin author writes `dependency = { name = ... required = yes }`,
        // sees it accepted, and believes the version range is being enforced.
        if (role == PackageRole::Presentation
            && !manifest->dependencies.empty())
        {
            diagnostics.Error(
                "dillen.authoring.presentation_package_not_authoritative",
                "Presentation Package '" + manifest->canonicalName
                    + "' declares dependencies; it is outside the determinism "
                      "closure, so nothing would ever resolve them"
            );
        }
        // Nothing authoritative may depend on a Presentation Package.
        //
        // The Package Lock is resolved from the Ruleset's package
        // requirements plus their dependency closure, and every Lock entry --
        // id, version, content_digest, load index -- is hashed into the
        // Ruleset Fingerprint, which in turn is what a save validates against.
        // So a Presentation Package that reached the closure by either route
        // would put the map skin inside the save identity: change the skin and
        // existing saves stop loading, and two clients with different skins
        // would compute different fingerprints for the same simulation.
        //
        // Presentation is loaded on the host side, outside the closure, and
        // that is what makes it deletable at the content level -- the same
        // property src/CMakeLists.txt gives it at the module level.
        for (const kernel::PackageDependency& dependency
            : manifest->dependencies)
        {
            const auto target = packageRoles.find(dependency.package);
            if (target != packageRoles.end()
                && target->second == PackageRole::Presentation)
            {
                diagnostics.Error(
                    "dillen.authoring.presentation_package_not_authoritative",
                    "Package '" + manifest->canonicalName
                        + "' depends on Presentation Package '"
                        + dependency.canonicalName
                        + "'; Presentation Packages are outside the "
                          "determinism closure and cannot be depended upon"
                );
            }
        }
    }
    // The same rule from the Ruleset side. A Ruleset requirement is the other
    // way into the Package Lock, and it does not go through any manifest's
    // dependency list.
    for (const kernel::RulesetPackageRequirement& requirement
        : composedRuleset_.packages)
    {
        const auto role = packageRoles.find(requirement.package);
        if (role != packageRoles.end()
            && role->second == PackageRole::Presentation)
        {
            diagnostics.Error(
                "dillen.authoring.presentation_package_not_authoritative",
                "Ruleset requires Presentation Package '"
                    + requirement.canonicalName
                    + "'; Presentation Packages are outside the determinism "
                      "closure and cannot enter the Package Lock"
            );
        }
    }
    if (diagnostics.HasErrors())
    {
        return false;
    }

    kernel::PackageLockReport packageReport;
    if (!kernel::PackageLockBuilder{}.Resolve(
            packageManifests_,
            composedRuleset_,
            packageLock_,
            packageReport))
    {
        for (const kernel::PackageLockIssue& issue : packageReport.issues)
        {
            diagnostics.Error(
                "dillen.authoring.package_lock_failed",
                issue.message
            );
        }
        return false;
    }
    const auto attachments = initialEntityComponents_.find(selection_.root.id);
    if (attachments != initialEntityComponents_.end())
        for (const auto& attachment : attachments->second)
            if (!packageLock_.Find(kernel::StablePackageId(attachment.sourcePackageName)))
            {
                diagnostics.Error("dillen.authoring.initial_entity_component_invalid",
                    "initial component source Package is outside the selected authoritative closure", attachment.sourceSpan);
                return false;
            }
    if (allStaticDefinitionRulesets_.count(selection_.root.id))
    {
        std::set<kernel::StaticDefinitionId> selected(
            composedRuleset_.requiredStaticDefinitions.begin(), composedRuleset_.requiredStaticDefinitions.end());
        for (const auto& definition : runtimeData_->staticDefinitions.All())
        {
            const auto layer = sourceLayers.find(definition.source.sourceName);
            if (layer == sourceLayers.end() || !layer->second.manifest
                || !packageLock_.Find(layer->second.manifest->id)) continue;
            if (selected.insert(definition.id).second)
                composedRuleset_.requiredStaticDefinitions.push_back(definition.id);
        }
    }
    if (rulesets_.Register(composedRuleset_) != kernel::RulesetRegisterResult::Added)
    {
        diagnostics.Error("dillen.authoring.ruleset_registry_rejected",
            "composed Ruleset could not be registered");
        return false;
    }
    rulesets_.Freeze();
    std::vector<kernel::SourceLockEntry> sourceEntries;
    sourceEntries.reserve(workspace.files.size());
    std::vector<source::SourceId> authoritativeSourceIds;
    authoritativeSourceIds.reserve(workspace.files.size());
    std::set<std::string> presentationNames;
    for (const auto& layerEntry : sourceLayers)
    {
        const std::string& layerName = layerEntry.first;
        const SourceLayerBinding& layer = layerEntry.second;
        // A Presentation Package is loaded, parsed and integrity-checked like
        // any other, and then stops here.
        //
        // It is deliberately absent from the Package Lock -- nothing
        // authoritative may require or depend on one -- so demanding Lock
        // membership would make a Presentation Package unloadable, and the
        // role would be decorative. Skipping the Source Lock as well is the
        // point rather than a shortcut: every Source Lock entry is hashed into
        // the Ruleset Fingerprint, so contributing one would put the map skin
        // inside the save identity and change the skin would stop existing
        // saves loading.
        //
        // What it keeps: its manifest is still validated, its content_digest
        // is still verified against the files on disk, and PackageRoleAllows
        // still governs what it may own. Tampering with a skin is a cosmetic
        // problem, not a determinism one, so it is reported without entering
        // the closure.
        if (layer.role == PackageRole::Presentation)
        {
            // Collected here rather than in the Declare pass, because this is
            // the one place that already knows a layer is Presentation and is
            // about to exclude it from everything the simulation is sealed
            // with. The assets still need somewhere to go.
            for (const parser::ParsedFile* file : layer.files)
            {
                if (file->result.artifact.type
                    != kPresentationAssetDocumentType)
                {
                    continue;
                }
                const PresentationAssetDocument* asset =
                    file->result.artifact.As<PresentationAssetDocument>();
                if (asset == nullptr)
                {
                    continue;
                }
                presentation_contract::PresentationAsset declared = asset->value;
                declared.source.sourceName = file->catalog.sourceLayerName;
                declared.source.virtualPath =
                    std::string(file->source->VirtualPath());
                // The payload resolves against the directory of the source
                // that declared it, so a Package stays relocatable and an
                // asset can never reach outside the Package that owns it.
                declared.source.physicalDirectory =
                    std::filesystem::path(file->catalog.physicalPath)
                        .parent_path()
                        .string();
                if (!presentationNames.emplace(declared.canonicalName).second)
                {
                    diagnostics.Error(
                        "dillen.authoring.presentation_asset_duplicate",
                        "Presentation Asset '" + declared.canonicalName
                            + "' is declared more than once"
                    );
                    continue;
                }
                runtimeData_->presentationAssets.push_back(std::move(declared));
            }
            continue;
        }
        const kernel::PackageLockEntry* locked = packageLock_.Find(
            layer.manifest->id
        );
        if (locked == nullptr
            || locked->version != layer.manifest->version
            || locked->contentDigest != layer.manifest->contentDigest)
        {
            diagnostics.Error(
                "dillen.authoring.package_source_not_selected",
                "Source Layer Package is absent from the resolved Package Lock: "
                    + layerName
            );
            continue;
        }
        for (const parser::ParsedFile* file : layer.files)
        {
            authoritativeSourceIds.push_back(file->source->Identity().id);
            sourceEntries.push_back({
                layer.manifest->id,
                layer.manifest->version,
                file->catalog.sourceLayerName,
                file->catalog.virtualPath,
                file->catalog.fingerprint,
                static_cast<std::uint64_t>(file->catalog.size)
            });
        }
    }
    runtimeData_->presentationFingerprint =
        presentation_contract::ComputePresentationFingerprint(runtimeData_->presentationAssets);

    if (diagnostics.HasErrors())
    {
        return false;
    }
    source::SourceMap authoritativeSourceMap;
    std::string sourceMapMessage;
    if (!workspace.sourceMap.BuildOriginClosure(
            authoritativeSourceIds,
            authoritativeSourceMap,
            sourceMapMessage))
    {
        diagnostics.Error(
            "dillen.authoring.source_lock_failed",
            sourceMapMessage
        );
        return false;
    }
    std::string sourceLockMessage;
    if (!kernel::SourceLockBuilder{}.Build(
            std::move(sourceEntries),
            sourceLock_,
            sourceLockMessage,
            &authoritativeSourceMap))
    {
        diagnostics.Error(
            "dillen.authoring.source_lock_failed",
            sourceLockMessage
        );
        return false;
    }
    std::map<std::string, const parser::NativeSourceBinding*> nativeLayouts;
    for (const auto& layout : resolvedNativeLayouts_) nativeLayouts.emplace(layout.name, &layout);
    using InvocationKey = std::pair<std::string, std::string>;
    std::map<InvocationKey, std::shared_ptr<const NativeCommandContext>> commandContexts;
    for (const auto& group : selection_.nativeCommandGroups)
    {
        const auto invocation = nativeLayouts.find(group.invocationBinding);
        const auto library = nativeLayouts.find(group.library);
        if (invocation == nativeLayouts.end() || library == nativeLayouts.end() || group.invocationNamespace.empty()
            || !authoritativeSourceMap.FindDocument(invocation->second->declarationSpan.begin.source)
            || !authoritativeSourceMap.FindDocument(library->second->declarationSpan.begin.source)
            || std::count_if(invocation->second->interactions.begin(), invocation->second->interactions.end(),
                [&](const auto& layout) { return layout.identityNamespace == group.invocationNamespace; }) != 1)
        {
            diagnostics.Error("native_binding.command_layout_missing", "expected one authoritative command invocation layout and library: "
                + group.invocationBinding + "/" + group.invocationNamespace + ", " + group.library);
            return false;
        }
        commandContexts.try_emplace(InvocationKey{group.invocationBinding, group.invocationNamespace});
    }
    NativeAssemblyBindingContext assemblyContext;
    assemblyContext.schemas = &componentSchemas_;
    std::map<InvocationKey, parser::NativeInteraction*> identities;
    std::map<InvocationKey, std::size_t> occurrenceCounts;
    std::map<kernel::ContextProgramId, parser::NativeInteraction*> optionalInteractions;
    const auto registerProgram = [&](const kernel::ContextProgramDefinition& definition) {
        const auto* previous = contextPrograms_.Find(definition.id);
        if (contextPrograms_.Register(definition) != kernel::ContextProgramRegisterResult::Added)
        {
            diagnostics.Error("native_binding.program_registration_failed",
                "duplicate or invalid context program: " + definition.canonicalName, definition.sourceSpan);
            if (previous)
                diagnostics.Error("native_binding.program_previous_declaration",
                    "previous declaration: " + previous->canonicalName, previous->sourceSpan);
            return false;
        }
        return true;
    };
    for (const auto& file : workspace.files)
    {
        if (!file.result.success || file.catalog.disposition != parser::CatalogDisposition::Active) continue;
        const auto* document = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        if (!document || !*document) continue;
        if ((*document)->assemblyLayout) assemblyContext.sources.push_back(document->get());
        const auto binding = nativeLayouts.find((*document)->bindingName);
        if (binding == nativeLayouts.end() || !binding->second->reportUnavailableInteraction) continue;
        for (auto& item : (*document)->interactions)
        {
            if (item.identity.empty()) continue;
            const InvocationKey key{item.layout.identityNamespace, item.identity};
            const auto [previous, added] = identities.emplace(key, &item);
            if (!added && binding->second->preserveDuplicateInteractions)
            {
                auto& occurrence = occurrenceCounts[key];
                do
                {
                    item.identity = key.second + ".occurrence." + std::to_string(++occurrence + 1);
                }
                while (!identities.emplace(InvocationKey{key.first, item.identity}, &item).second);
                diagnostics.Warning("native_binding.interaction_occurrence",
                    "direct lookup keeps the first definition; additional entry: " + key.first + "::" + item.identity,
                    parser::ConvertSyntaxSpan(item.entry->span));
                continue;
            }
            if (!added)
            {
                item.unavailableReason = "duplicate interaction identity: " + item.layout.identityNamespace + "::" + item.identity;
                previous->second->unavailableReason = item.unavailableReason;
            }
        }
    }
    for (const auto& file : workspace.files)
    {
        const auto* artifact = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        if (!artifact || !*artifact) continue;
        auto& document = **artifact;
        const auto declared = nativeLayouts.find(document.bindingName);
        if (declared == nativeLayouts.end())
        {
            diagnostics.Error("native_binding.layout_missing", "native document layout is not loaded");
            return false;
        }
        document.SetOperators(declared->second->SharedOperators());
        for (auto& interaction : document.interactions)
            for (const auto& layout : declared->second->interactions)
                if (interaction.layout.itemPath == layout.itemPath) interaction.layout = layout;
        const bool registered = std::any_of(declared->second->interactions.begin(),
            declared->second->interactions.end(),
            [](const auto& layout) { return !layout.identityNamespace.empty(); });
        if (!registered) continue;
        std::vector<BoundNativeInteraction> bound;
        if (declared->second->reportUnavailableInteraction)
        {
            if (!document.structured) continue;
            for (auto& item : document.interactions)
            {
                parser::DiagnosticBag issues;
                kernel::ContextProgramDefinition definition;
                if (item.unavailableReason.empty()
                    && BindNativeSourceDocument(document, bound, issues, &runtimeData_->staticDefinitions,
                        &assemblyContext, nativeSemanticCache_.get(), &item)
                    && bound.size() == 1 && BuildNativeContextProgram(bound.front(), definition, issues)
                    && !issues.HasErrors())
                {
                    definition.reportUnavailable = true;
                    if (!registerProgram(definition)) return false;
                    optionalInteractions.emplace(definition.id, &item);
                    for (const auto& issue : issues.All()) diagnostics.Append(issue);
                    continue;
                }
                if (item.unavailableReason.empty())
                    item.unavailableReason = issues.All().empty() ? "incomplete interaction"
                        : issues.All().front().code + ": " + issues.All().front().message;
                diagnostics.Warning("native_binding.interaction_unavailable",
                    file.catalog.virtualPath + " [" + item.identity + "]: " + item.unavailableReason,
                    issues.All().empty() ? parser::ConvertSyntaxSpan(item.entry->span) : issues.All().front().span);
            }
            continue;
        }
        if (!BindNativeSourceDocument(document, bound, diagnostics, &runtimeData_->staticDefinitions,
                &assemblyContext, nativeSemanticCache_.get()))
        {
            if (!diagnostics.HasErrors())
                diagnostics.Error("native_binding.document_failed", "Native binding failed: " + file.catalog.virtualPath);
            return false;
        }
        for (const auto& interaction : bound)
        {
            if (interaction.identityNamespace.empty()) continue;
            if (!commandContexts.empty() && interaction.subject && interaction.unguardedInvocation
                && file.catalog.disposition == parser::CatalogDisposition::Active
                && authoritativeSourceMap.FindDocument(file.source->Id()))
            {
                const auto context = commandContexts.find({document.bindingName, interaction.identityNamespace});
                if (context != commandContexts.end() && !context->second)
                    context->second = std::make_shared<const NativeCommandContext>(
                        NativeCommandContext{*interaction.subject, *interaction.unguardedInvocation});
            }
            kernel::ContextProgramDefinition definition;
            if (!BuildNativeContextProgram(interaction, definition, diagnostics))
            {
                if (!diagnostics.HasErrors())
                    diagnostics.Error("native_binding.program_failed", "Context construction failed: " + file.catalog.virtualPath);
                return false;
            }
            if (!registerProgram(definition)) return false;
        }
    }
    std::set<const kernel::AlgorithmSemanticEffectTemplate*> lockedTemplates;
    
    const auto lockedBody = [&](const kernel::AlgorithmSemanticEffectBlock& root) -> bool
    {
    std::vector<
        const kernel::AlgorithmSemanticEffectBlock*> pending{&root};
    while (!pending.empty())
    {
        const auto* block = pending.back();
        pending.pop_back();

        for (auto it = block->blocks.rbegin();
             it != block->blocks.rend(); ++it)
        {
            pending.push_back(&*it);
        }

        if (block->templateCall)
        {
            const auto& definition =
                block->templateCall->definition;

            if (!definition
                || !authoritativeSourceMap.FindDocument(
                    definition->body.sourceSpan.begin.source))
            {
                return false;
            }

            if (lockedTemplates.insert(
                    definition.get()).second)
            {
                pending.push_back(&definition->body);
            }
        }
    }
    return true;
    };
    for (const auto& group : selection_.nativeCommandGroups)
    {
        const auto& context = commandContexts.at({group.invocationBinding, group.invocationNamespace});
        if (!context)
        {
            diagnostics.Error("native_binding.command_context_missing",
                "no authoritative explicitly invocable interaction in " + group.invocationNamespace);
            return false;
        }
        for (const auto& operation : group.operations)
        {
            auto effect = BindNativeCommandTemplate(*nativeLayouts.at(group.library), operation, diagnostics, *nativeSemanticCache_);
            if (!effect) return false;
            if (!authoritativeSourceMap.FindDocument(effect->body.sourceSpan.begin.source) || !lockedBody(effect->body))
            {
                diagnostics.Error("native_binding.command_body_unlocked", "native command uses an unlocked effect: "
                    + group.library + "::" + operation, effect->body.sourceSpan);
                return false;
            }
            if (!runtimeData_->nativeCommands.emplace(std::make_pair(group.library, operation),
                    NativeEffectCommand{context, std::move(effect)}).second)
            {
                diagnostics.Error("native_binding.command_duplicate", "duplicate native command: " + group.library + "::" + operation);
                return false;
            }
        }
    }
    contextPrograms_.Freeze();
    if (!kernel::RuntimeCompiler{}.Compile(
            composedRuleset_,
            packageLock_,
            sourceLock_,
            mechanismSchemas_,
            componentSchemas_,
            relationSchemas_,
            staticDefinitionSchemas_,
            algorithms_,
            mechanismDefinitions_,
            entityDefinitions_,
            relationDefinitions_,
            runtimeData_->staticDefinitions,
            mechanismSpawns_,
            capabilityContracts_,
            runtimeData_->catalog,
            compileReport_,
            &authoritativeSourceMap,
            &contextPrograms_))
    {
        for (const kernel::RuntimeCompileIssue& issue
            : compileReport_.issues)
        {
            diagnostics.Error(
                "dillen.authoring.runtime_compile_failed",
                issue.subject + ": " + issue.message, issue.sourceSpan
            );
        }
        for (const kernel::RulesetIntegrityIssue& issue
            : compileReport_.integrity.issues)
        {
            diagnostics.Error(
                "dillen.authoring.integrity_failed",
                issue.subject + ": " + issue.message
            );
        }
        return false;
    }
    for (const auto& issue : compileReport_.unavailableOptionalCalls)
        diagnostics.Warning("native_binding.optional_call_unavailable",
            issue.subject + ": " + issue.message, issue.sourceSpan);
    for (const auto& [id, issue] : compileReport_.unavailableContexts)
    {
        auto& item = *optionalInteractions.at(id);
        item.unavailableReason = issue.message;
        diagnostics.Warning("native_binding.interaction_unavailable",
            issue.subject + ": " + issue.message, parser::ConvertSyntaxSpan(item.entry->span));
    }
    for (const auto& initializer : InitialWorldPrograms())
    {
        const auto* program = runtimeData_->catalog.FindContextProgram(kernel::StableContextProgramId(initializer.programName));
        const auto type = kernel::StableEntityTypeId(initializer.entityTypeName);
        if (!program || program->Precondition().subject.subjectKind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
            || program->Precondition().subject.type.referenceType != std::optional<std::uint64_t>(type.value)
            || std::none_of(program->entries.begin(), program->entries.end(), [](const auto& entry) { return !entry.id; })
            || !program->entries.front().transaction.effects.subject.roles.empty())
        {
            diagnostics.Error("dillen.authoring.initial_world_program_invalid", "initializer requires a selected program of the declared Entity type, without choices or ambient roles", initializer.sourceSpan);
            return false;
        }
    }
    // After the catalog is frozen, because that is the first moment the
    // question can be answered. A Binding claims something about the Ruleset;
    // the Ruleset does not exist until here.
    if (!ValidatePresentationRequirements(
            runtimeData_->presentationAssets,
            runtimeData_->catalog,
            diagnostics))
    {
        return false;
    }
    runtimeDataReady_ = true;
    return true;
}

const kernel::MechanismSchemaRegistry&
AuthoringSession::MechanismSchemas() const noexcept
{
    return mechanismSchemas_;
}

const std::vector<NativeAssemblySelection>& AuthoringSession::NativeAssemblies() const noexcept
{
    return nativeAssemblies_;
}

std::vector<NativeAssemblySelection> AuthoringSession::ReleaseNativeAssemblies()
{
    if (!runtimeDataReady_ || !runtimeData_ || !runtimeData_->catalog.IsFrozen())
        throw std::logic_error("Native assembly transfer requires successful validation and a frozen catalog");
    return std::exchange(nativeAssemblies_, {});
}

const std::vector<InitialWorldProgram>& AuthoringSession::InitialWorldPrograms() const noexcept
{
    static const std::vector<InitialWorldProgram> empty;
    const auto found = initialWorldPrograms_.find(selection_.root.id);
    return found == initialWorldPrograms_.end() ? empty : found->second;
}

std::unique_ptr<AuthoringRuntimeData> AuthoringSession::ReleaseRuntimeData()
{
    if (!runtimeDataReady_ || !runtimeData_ || !runtimeData_->catalog.IsFrozen())
        throw std::logic_error("Authoring runtime data requires successful validation and a frozen catalog");
    runtimeDataReady_ = false;
    return std::move(runtimeData_);
}

const AuthoringRuntimeData& AuthoringSession::RuntimeData() const
{
    if (!runtimeData_)
        throw std::logic_error("Authoring runtime data was already released");
    return *runtimeData_;
}

const kernel::AlgorithmRegistry&
AuthoringSession::Algorithms() const noexcept
{
    return algorithms_;
}

const kernel::MechanismDefinitionRegistry&
AuthoringSession::MechanismDefinitions() const noexcept
{
    return mechanismDefinitions_;
}

const kernel::MechanismSpawnDefinitionRegistry&
AuthoringSession::MechanismSpawns() const noexcept
{
    return mechanismSpawns_;
}

const kernel::RelationSchemaRegistry&
AuthoringSession::RelationSchemas() const noexcept
{
    return relationSchemas_;
}

const kernel::RelationDefinitionRegistry&
AuthoringSession::RelationDefinitions() const noexcept
{
    return relationDefinitions_;
}

const kernel::StaticDefinitionSchemaRegistry&
AuthoringSession::StaticDefinitionSchemas() const noexcept
{
    return staticDefinitionSchemas_;
}

const kernel::StaticDefinitionRegistry&
AuthoringSession::StaticDefinitions() const
{
    return RuntimeData().staticDefinitions;
}

const kernel::RulesetRegistry& AuthoringSession::Rulesets() const noexcept
{
    return rulesets_;
}

const kernel::RulesetDefinition*
AuthoringSession::ComposedRuleset() const noexcept
{
    return composed_ ? &composedRuleset_ : nullptr;
}

const kernel::FrozenRuntimeCatalog&
AuthoringSession::RuntimeCatalog() const
{
    return RuntimeData().catalog;
}

const kernel::PackageLock&
AuthoringSession::LockedPackages() const noexcept
{
    return packageLock_;
}

const kernel::SourceLock&
AuthoringSession::LockedSources() const noexcept
{
    return sourceLock_;
}

const kernel::RuntimeCompileReport&
AuthoringSession::CompileReport() const noexcept
{
    return compileReport_;
}

const std::vector<presentation_contract::PresentationAsset>&
AuthoringSession::PresentationAssets() const
{
    return RuntimeData().presentationAssets;
}

presentation_contract::PresentationFingerprint
AuthoringSession::PresentationFingerprint() const
{
    return RuntimeData().presentationFingerprint;
}

}
