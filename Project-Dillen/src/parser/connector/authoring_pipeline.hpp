#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <set>
#include <utility>
#include <vector>

#include "algorithm_registry.hpp"
#include "component_schema.hpp"
#include "entity_definition_registry.hpp"
#include "file_catalog.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "package_manifest.hpp"
#include "relation_definition_registry.hpp"
#include "parser_registry.hpp"
#include "resolver.hpp"
#include "ruleset.hpp"
#include "presentation_asset.hpp"
#include "ruleset_composition.hpp"
#include "runtime_capability_contract.hpp"
#include "runtime_compiler.hpp"
#include "source_lock.hpp"
#include "static_definition_registry.hpp"
#include "template_registry.hpp"
#include "initial_world_program.hpp"
#include "native_assembly_binding.hpp"
#include "native_semantic_binding.hpp"
#include "native_source_layout.hpp"

namespace dillen::authoring {

class NativeSemanticBindingCache;

struct SelectedRulesetVersion
{
    kernel::RulesetId id;
    std::string canonicalName;
    std::uint32_t version = 0;
};

struct AuthoringLaunchSelection
{
    struct NativeCommandGroup
    {
        std::string invocationBinding;
        std::string invocationNamespace;
        std::string library;
        std::vector<std::string> operations;
    };

    SelectedRulesetVersion root;
    std::vector<SelectedRulesetVersion> extensions;
    bool requireExplicitPackageRoles = false;
    std::vector<NativeCommandGroup> nativeCommandGroups;
};

struct AuthoringRuntimeData
{
    kernel::FrozenRuntimeCatalog catalog;
    std::map<std::string, std::string> luaModules;
    kernel::StaticDefinitionRegistry staticDefinitions;
    std::vector<presentation_contract::PresentationAsset> presentationAssets;
    presentation_contract::PresentationFingerprint presentationFingerprint;
    std::map<std::pair<std::string, std::string>, NativeEffectCommand> nativeCommands;
};

class AuthoringSession
{
public:
    explicit AuthoringSession(AuthoringLaunchSelection selection);

    bool Register(
        parser::TemplateRegistry& templates,
        parser::ParserRegistry& parsers,
        parser::Resolver& resolver
    );

    const kernel::MechanismSchemaRegistry& MechanismSchemas()
        const noexcept;
    const kernel::AlgorithmRegistry& Algorithms() const noexcept;
    const kernel::MechanismDefinitionRegistry& MechanismDefinitions()
        const noexcept;
    const kernel::MechanismSpawnDefinitionRegistry& MechanismSpawns()
        const noexcept;
    const kernel::RelationSchemaRegistry& RelationSchemas() const noexcept;
    const kernel::RelationDefinitionRegistry& RelationDefinitions()
        const noexcept;
    const kernel::StaticDefinitionSchemaRegistry& StaticDefinitionSchemas()
        const noexcept;
    const kernel::StaticDefinitionRegistry& StaticDefinitions()
        const;
    const kernel::RulesetRegistry& Rulesets() const noexcept;
    const kernel::RulesetDefinition* ComposedRuleset() const noexcept;
    const kernel::FrozenRuntimeCatalog& RuntimeCatalog() const;
    const kernel::PackageLock& LockedPackages() const noexcept;
    const kernel::SourceLock& LockedSources() const noexcept;
    const kernel::RuntimeCompileReport& CompileReport() const noexcept;
    const std::vector<InitialWorldProgram>& InitialWorldPrograms() const noexcept;
    const std::vector<NativeAssemblySelection>& NativeAssemblies() const noexcept;
    std::vector<NativeAssemblySelection> ReleaseNativeAssemblies();
    std::unique_ptr<AuthoringRuntimeData> ReleaseRuntimeData();

    // Presentation, which is deliberately NOT part of the Runtime Catalog.
    //
    // A Presentation Package is outside the determinism closure: it does not
    // enter the Package Lock, the Source Lock or the Ruleset Fingerprint, so
    // changing a skin cannot invalidate a save. It still needs an identity of
    // its own -- one a viewer can compare or cache against -- and that is what
    // PresentationFingerprint() is. It is computed over the declared assets
    // only, so it moves when the skin moves and never when the simulation
    // does.
    const std::vector<presentation_contract::PresentationAsset>& PresentationAssets()
        const;
    presentation_contract::PresentationFingerprint PresentationFingerprint() const;

private:
    const AuthoringRuntimeData& RuntimeData() const;

    bool Declare(
        parser::ParseWorkspace& workspace,
        parser::DiagnosticBag& diagnostics
    );
    bool Resolve(
        parser::ParseWorkspace& workspace,
        parser::DiagnosticBag& diagnostics
    );
    bool ValidateAndCompile(
        parser::ParseWorkspace& workspace,
        parser::DiagnosticBag& diagnostics
    );

    AuthoringLaunchSelection selection_;
    std::unique_ptr<AuthoringRuntimeData> runtimeData_;
    std::vector<NativeAssemblySelection> nativeAssemblies_;
    std::vector<parser::NativeSourceBinding> resolvedNativeLayouts_;
    std::shared_ptr<NativeSemanticBindingCache> nativeSemanticCache_;
    kernel::MechanismSchemaRegistry mechanismSchemas_;
    kernel::ComponentSchemaRegistry componentSchemas_;
    kernel::RelationSchemaRegistry relationSchemas_;
    kernel::AlgorithmRegistry algorithms_;
    kernel::ContextProgramRegistry contextPrograms_;
    kernel::MechanismDefinitionRegistry mechanismDefinitions_;
    kernel::EntityDefinitionRegistry entityDefinitions_;
    kernel::RelationDefinitionRegistry relationDefinitions_;
    kernel::StaticDefinitionSchemaRegistry staticDefinitionSchemas_;
    kernel::MechanismSpawnDefinitionRegistry mechanismSpawns_;
    kernel::RuntimeCapabilityContractRegistry capabilityContracts_;
    kernel::PackageManifestRegistry packageManifests_;
    kernel::RulesetRegistry rulesets_;
    std::vector<kernel::RootRulesetDefinition> rootRulesets_;
    std::vector<kernel::ExtensionRulesetDefinition> extensionRulesets_;
    std::set<kernel::RulesetId> allStaticDefinitionRulesets_;
    std::map<kernel::RulesetId, std::vector<InitialWorldProgram>> initialWorldPrograms_;
    std::map<kernel::RulesetId, std::vector<InitialEntityComponent>> initialEntityComponents_;
    kernel::RulesetDefinition composedRuleset_;
    kernel::PackageLock packageLock_;
    kernel::SourceLock sourceLock_;
    kernel::RuntimeCompileReport compileReport_;
    bool composed_ = false;
    bool runtimeDataReady_ = false;
};

}
