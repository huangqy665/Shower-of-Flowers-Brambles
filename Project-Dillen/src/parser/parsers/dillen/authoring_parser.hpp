#pragma once

#include <optional>
#include <deque>
#include <memory>
#include <map>
#include <string>
#include <variant>

#include "algorithm_registry.hpp"
#include "algorithm_semantic_ir.hpp"
#include "component_schema.hpp"
#include "entity_definition.hpp"
#include "mechanism_definition.hpp"
#include "mechanism_schema.hpp"
#include "presentation_asset.hpp"
#include "mechanism_spawn_definition.hpp"
#include "package_manifest.hpp"
#include "parse_result.hpp"
#include "parser_cursor.hpp"
#include "ruleset_composition.hpp"
#include "relation_definition.hpp"
#include "relation_schema.hpp"
#include "runtime_capability_contract.hpp"
#include "static_definition_composition.hpp"
#include "static_definition_registry.hpp"
#include "static_entity_binding.hpp"
#include "initial_world_program.hpp"

namespace dillen::authoring {

using SemanticTemplateCalls = std::map<std::string, std::shared_ptr<kernel::AlgorithmSemanticTemplateCall>>;

bool ParseSemanticScopeNode(
    const syntax::Node& node,
    kernel::AlgorithmSemanticScope& output,
    parser::DiagnosticBag& diagnostics
);

bool ParseSemanticEffectBlockNode(
    const syntax::Node& node,
    kernel::AlgorithmSemanticEffectBlock& output,
    parser::DiagnosticBag& diagnostics,
    const SemanticTemplateCalls* calls = nullptr
);

bool ParseSemanticProgramNode(
    const syntax::Node& node,
    kernel::AlgorithmSemanticProgram& output,
    parser::DiagnosticBag& diagnostics,
    const SemanticTemplateCalls* calls = nullptr
);

bool ParseSemanticPredicateNode(const syntax::Node& node, kernel::AlgorithmSemanticPredicate& output,
    parser::DiagnosticBag& diagnostics);

inline constexpr parser::DialectId kDillenAuthoringDialect =
    0x44494C4C454E0001ULL;

inline constexpr parser::ParserId kMechanismTemplateParser =
    0x44494C4C454E1001ULL;
inline constexpr parser::ParserId kAlgorithmDescriptorParser =
    0x44494C4C454E1002ULL;
inline constexpr parser::ParserId kMechanismDefinitionParser =
    0x44494C4C454E1003ULL;
inline constexpr parser::ParserId kMechanismSpawnParser =
    0x44494C4C454E1004ULL;
inline constexpr parser::ParserId kRulesetParser =
    0x44494C4C454E1005ULL;
inline constexpr parser::ParserId kComponentSchemaParser =
    0x44494C4C454E1006ULL;
inline constexpr parser::ParserId kEntityDefinitionParser =
    0x44494C4C454E1007ULL;
inline constexpr parser::ParserId kRelationSchemaParser =
    0x44494C4C454E1008ULL;
inline constexpr parser::ParserId kRelationDefinitionParser =
    0x44494C4C454E1009ULL;
inline constexpr parser::ParserId kPackageManifestParser =
    0x44494C4C454E100AULL;
inline constexpr parser::ParserId kCapabilityContractParser =
    0x44494C4C454E100BULL;
// Bulk forms. One document, many kernel objects.
//
// A world map is 14187 Entities and 41693 Relations. One file each would put
// 55880 entries in the Source Lock, hash every one of them into the Ruleset
// Fingerprint, and take the content digest over 55880 files -- for content
// that is generated in a single pass from one corpus and only ever changes all
// at once. The table forms exist so that a generated world is a handful of
// sources, not tens of thousands.
inline constexpr parser::ParserId kEntityTableParser =
    0x44494C4C454E100CULL;
inline constexpr parser::ParserId kRelationTableParser =
    0x44494C4C454E100DULL;
// The first thing a Presentation Package may own.
inline constexpr parser::ParserId kPresentationAssetParser =
    0x44494C4C454E100EULL;
inline constexpr parser::ParserId kSpawnTableParser =
    0x44494C4C454E100FULL;
inline constexpr parser::ParserId kStaticDefinitionSchemaParser =
    0x44494C4C454E1010ULL;
inline constexpr parser::ParserId kStaticDefinitionParser =
    0x44494C4C454E1011ULL;
inline constexpr parser::ParserId kStaticDefinitionTableParser =
    0x44494C4C454E1012ULL;

inline constexpr parser::DefinitionTypeId kMechanismTemplateDocumentType =
    0x44494C4C454E2001ULL;
inline constexpr parser::DefinitionTypeId kAlgorithmDescriptorDocumentType =
    0x44494C4C454E2002ULL;
inline constexpr parser::DefinitionTypeId kMechanismDefinitionDocumentType =
    0x44494C4C454E2003ULL;
inline constexpr parser::DefinitionTypeId kMechanismSpawnDocumentType =
    0x44494C4C454E2004ULL;
inline constexpr parser::DefinitionTypeId kRulesetDocumentType =
    0x44494C4C454E2005ULL;
inline constexpr parser::DefinitionTypeId kComponentSchemaDocumentType =
    0x44494C4C454E2006ULL;
inline constexpr parser::DefinitionTypeId kEntityDefinitionDocumentType =
    0x44494C4C454E2007ULL;
inline constexpr parser::DefinitionTypeId kRelationSchemaDocumentType =
    0x44494C4C454E2008ULL;
inline constexpr parser::DefinitionTypeId kRelationDefinitionDocumentType =
    0x44494C4C454E2009ULL;
inline constexpr parser::DefinitionTypeId kPackageManifestDocumentType =
    0x44494C4C454E200AULL;
inline constexpr parser::DefinitionTypeId kCapabilityContractDocumentType =
    0x44494C4C454E200BULL;
inline constexpr parser::DefinitionTypeId kEntityTableDocumentType =
    0x44494C4C454E200CULL;
inline constexpr parser::DefinitionTypeId kRelationTableDocumentType =
    0x44494C4C454E200DULL;
inline constexpr parser::DefinitionTypeId kPresentationAssetDocumentType =
    0x44494C4C454E200EULL;
inline constexpr parser::DefinitionTypeId kSpawnTableDocumentType =
    0x44494C4C454E200FULL;
inline constexpr parser::DefinitionTypeId kStaticDefinitionSchemaDocumentType =
    0x44494C4C454E2010ULL;
inline constexpr parser::DefinitionTypeId kStaticDefinitionDocumentType =
    0x44494C4C454E2011ULL;
inline constexpr parser::DefinitionTypeId kStaticDefinitionTableDocumentType =
    0x44494C4C454E2012ULL;

template <typename T>
struct AuthoringDocument
{
    T value;
    parser::SourceSpan declarationSpan;
};

using MechanismTemplateDocument =
    AuthoringDocument<kernel::MechanismSchema>;
struct DeferredAlgorithmSemanticProgram
{
    std::deque<std::string> text;
    syntax::Node node;
};

struct AlgorithmDescriptorDocument : AuthoringDocument<kernel::AlgorithmDescriptor>
{
    std::shared_ptr<const DeferredAlgorithmSemanticProgram> deferredSemanticProgram;
};
using MechanismDefinitionDocument =
    AuthoringDocument<kernel::MechanismDefinition>;
using MechanismSpawnDocument =
    AuthoringDocument<kernel::MechanismSpawnDefinition>;
using ComponentSchemaDocument =
    AuthoringDocument<kernel::ComponentSchema>;
using EntityDefinitionDocument =
    AuthoringDocument<kernel::EntityDefinition>;
using RelationSchemaDocument =
    AuthoringDocument<kernel::RelationSchema>;
using RelationDefinitionDocument =
    AuthoringDocument<kernel::RelationDefinition>;

enum class PackageRole
{
    Unspecified,
    Contract,
    Mechanism,
    Content,
    Presentation
};

struct PackageManifestDocument
{
    kernel::PackageManifest value;
    PackageRole role = PackageRole::Unspecified;
    parser::SourceSpan declarationSpan;
};
using CapabilityContractDocument =
    AuthoringDocument<kernel::RuntimeCapabilityContract>;
// The only documents that carry more than one kernel object.
struct EntityTableDocument
{
    std::vector<kernel::EntityDefinition> value;
    parser::SourceSpan declarationSpan;
    std::optional<StaticEntityTableBinding> staticSource;
};
struct RelationTableDocument
{
    std::vector<kernel::RelationDefinition> value;
    parser::SourceSpan declarationSpan;
    std::optional<StaticRelationTableBinding> staticSource;
};
using SpawnTableDocument =
    AuthoringDocument<std::vector<kernel::MechanismSpawnDefinition>>;
using PresentationAssetDocument =
    AuthoringDocument<presentation_contract::PresentationAsset>;
using StaticDefinitionSchemaDocument =
    AuthoringDocument<kernel::StaticDefinitionSchema>;
// A draft rather than a Definition: `extends` and `abstract` are not resolved
// until every source has been read, so that composition cannot depend on the
// order files happen to arrive in.
using StaticDefinitionDocument =
    AuthoringDocument<kernel::StaticDefinitionDraft>;
using StaticDefinitionTableDocument =
    AuthoringDocument<std::vector<kernel::StaticDefinitionDraft>>;

struct RulesetDocument
{
    bool requireAllStaticDefinitions = false;
    std::vector<InitialWorldProgram> initialWorldPrograms;
    std::vector<InitialEntityComponent> initialEntityComponents;
    std::variant<
        kernel::RootRulesetDefinition,
        kernel::ExtensionRulesetDefinition
    > value;
    parser::SourceSpan declarationSpan;
};

bool ParseMechanismTemplate(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseAlgorithmDescriptor(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseMechanismDefinition(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseMechanismSpawn(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseRuleset(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseComponentSchema(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseEntityDefinition(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseRelationSchema(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseSpawnTable(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);

bool ParsePresentationAsset(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);

bool ParseEntityTable(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);

bool ParseRelationTable(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);

bool ParseRelationDefinition(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParsePackageManifest(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseCapabilityContract(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseStaticDefinitionSchema(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseStaticDefinition(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);
bool ParseStaticDefinitionTable(
    parser::ParserCursor& cursor,
    parser::ParseArtifact& artifact
);

}
