#include "language_frontend.hpp"

#include <set>
#include <utility>

#include "language_ids.hpp"
#include "lua_document.hpp"

namespace dillen::frontend {

namespace {

using namespace dillen::authoring;

struct Form
{
    parser::TemplateId templateId;
    parser::ParserId parserId;
    parser::DefinitionTypeId declarationType;
    const char* name;
    const char* pattern;
};

const Form forms[] = {
    {0x44494C4C454E3001ULL,
     kMechanismTemplateParser,
     kMechanismTemplateDocumentType,
     "dillen_mechanism_template",
     "mechanisms/**/*.dmechanism"},

    {0x44494C4C454E3002ULL,
     kAlgorithmDescriptorParser,
     kAlgorithmDescriptorDocumentType,
     "dillen_algorithm_descriptor",
     "algorithms/**/*.dalgorithm"},

    {0x44494C4C454E3003ULL,
     kMechanismDefinitionParser,
     kMechanismDefinitionDocumentType,
     "dillen_mechanism_definition",
     "definitions/**/*.ddefinition"},

    {0x44494C4C454E3004ULL,
     kMechanismSpawnParser,
     kMechanismSpawnDocumentType,
     "dillen_mechanism_spawn",
     "spawns/**/*.dspawn"},

    {0x44494C4C454E3005ULL,
     kRulesetParser,
     kRulesetDocumentType,
     "dillen_ruleset",
     "rulesets/**/*.druleset"},

    {0x44494C4C454E3006ULL,
     kComponentSchemaParser,
     kComponentSchemaDocumentType,
     "dillen_component_schema",
     "components/**/*.dcomponent"},

    {0x44494C4C454E3007ULL,
     kEntityDefinitionParser,
     kEntityDefinitionDocumentType,
     "dillen_entity_definition",
     "entities/**/*.dentity"},

    {0x44494C4C454E3008ULL,
     kRelationSchemaParser,
     kRelationSchemaDocumentType,
     "dillen_relation_schema",
     "relations/schemas/**/*.drelation"},

    {0x44494C4C454E3009ULL,
     kRelationDefinitionParser,
     kRelationDefinitionDocumentType,
     "dillen_relation_definition",
     "relations/definitions/**/*.drelationdef"},

    {0x44494C4C454E0FF1ULL,
     kEntityTableParser,
     kEntityTableDocumentType,
     "dillen_entity_table",
     "entities/**/*.dentitytable"},

    {0x44494C4C454E0FF2ULL,
     kRelationTableParser,
     kRelationTableDocumentType,
     "dillen_relation_table",
     "relations/definitions/**/*.drelationtable"},

    {0x44494C4C454E0FF3ULL,
     kPresentationAssetParser,
     kPresentationAssetDocumentType,
     "dillen_presentation_asset",
     "**/*.dasset"},

    {0x44494C4C454E0FF4ULL,
     kSpawnTableParser,
     kSpawnTableDocumentType,
     "dillen_spawn_table",
     "spawns/**/*.dspawntable"},

    {0x44494C4C454E300AULL,
     kPackageManifestParser,
     kPackageManifestDocumentType,
     "dillen_package_manifest",
     "packages/**/*.dpackage"},

    {0x44494C4C454E300FULL,
     kPackageManifestParser,
     kPackageManifestDocumentType,
     "dillen_mounted_package_manifest",
     "**/*/packages/**/*.dpackage"},

    {0x44494C4C454E300BULL,
     kCapabilityContractParser,
     kCapabilityContractDocumentType,
     "dillen_capability_contract",
     "capabilities/**/*.dcapability"},

    {0x44494C4C454E300CULL,
     kStaticDefinitionSchemaParser,
     kStaticDefinitionSchemaDocumentType,
     "dillen_static_definition_schema",
     "static/schemas/**/*.ddefschema"},

    {0x44494C4C454E300DULL,
     kStaticDefinitionParser,
     kStaticDefinitionDocumentType,
     "dillen_static_definition",
     "static/definitions/**/*.dstatic"},

    {0x44494C4C454E300EULL,
     kStaticDefinitionTableParser,
     kStaticDefinitionTableDocumentType,
     "dillen_static_definition_table",
     "static/definitions/**/*.dstatictable"},
};

}

bool RegisterLanguageFrontend(
    parser::TemplateRegistry& templates,
    parser::ParserRegistry& parsers
)
{
    for (const auto& form : forms)
    {
        parser::FileTemplate fileTemplate;

        fileTemplate.id = form.templateId;
        fileTemplate.name = form.name;
        fileTemplate.pattern = form.pattern;
        fileTemplate.parser = form.parserId;
        fileTemplate.dialect = kDillenAuthoringDialect;
        fileTemplate.priority = 1000;

        if (!templates.Register(std::move(fileTemplate)))
        {
            return false;
        }
    }

    std::set<parser::ParserId> registered;

    for (const auto& form : forms)
    {
        // 根包和挂载包的路径共用同一个解析器。
        if (!registered.insert(form.parserId).second)
        {
            continue;
        }

        parser::ParserDescriptor descriptor;

        descriptor.id = form.parserId;
        descriptor.name = form.name;
        descriptor.inputDialect = kDillenAuthoringDialect;
        descriptor.outputType = kLanguageDocumentType;
        descriptor.schemaVersion = 1;
        descriptor.parseSource =
            [id = form.parserId, type = form.declarationType](
            std::shared_ptr<const parser::SourceBuffer> source,
            parser::DiagnosticBag& diagnostics,
            parser::ParseArtifact& artifact
            )
        {
            return ParseLanguageDocument(
                    std::move(source),
                    id,
                    type,
                    diagnostics,
                    artifact
            );
        };

        if (!parsers.Register(std::move(descriptor)))
        {
            return false;
        }
    }

    return RegisterLuaFrontend(templates, parsers);
}

}
