#include "building_definition_slice.hpp"

#include <charconv>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include "building_definition_parser.hpp"
#include "country_tag_slice.hpp"

namespace dillen::parser::hoi3 {

namespace {

namespace content = dillen::compatibility::hoi3::content;

bool ReadDecimal(
    const BuildingFieldDeclaration& field,
    DiagnosticBag& diagnostics,
    std::optional<double>& output
)
{
    if (field.valueKind != TokenKind::Number)
    {
        diagnostics.Error(
            "hoi3.building.field_not_a_number",
            "building field '" + field.key + "' must be a number",
            field.valueSpan
        );
        return false;
    }
    double value = 0.0;
    const char* begin = field.value.data();
    const char* end = field.value.data() + field.value.size();
    const auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc{} || result.ptr != end)
    {
        diagnostics.Error(
            "hoi3.building.field_not_a_decimal",
            "building field '" + field.key + "' must be a decimal",
            field.valueSpan
        );
        return false;
    }
    output = value;
    return true;
}

bool ReadBoolean(
    const BuildingFieldDeclaration& field,
    DiagnosticBag& diagnostics,
    std::optional<bool>& output
)
{
    if (field.value == "yes")
    {
        output = true;
        return true;
    }
    if (field.value == "no")
    {
        output = false;
        return true;
    }
    diagnostics.Error(
        "hoi3.building.field_not_a_boolean",
        "building field '" + field.key + "' must be yes or no",
        field.valueSpan
    );
    return false;
}

// Classifies one corpus key onto the normalized field it describes.
//
// An unrecognised key is an error, not a shrug. The whole point of a
// normalized Source IR is that it states what the corpus says; a key silently
// dropped here would be a fact the corpus carried and the pipeline lost, and
// nothing downstream could ever notice it was missing.
bool ApplyField(
    const BuildingFieldDeclaration& field,
    DiagnosticBag& diagnostics,
    content::BuildingDefinition& definition
)
{
    if (field.key == "completion_size")
    {
        return ReadDecimal(field, diagnostics, definition.completionSize);
    }
    if (field.key == "damage_factor")
    {
        return ReadDecimal(field, diagnostics, definition.damageFactor);
    }
    if (field.key == "cost")
    {
        return ReadDecimal(field, diagnostics, definition.cost);
    }
    if (field.key == "time")
    {
        return ReadDecimal(field, diagnostics, definition.time);
    }
    if (field.key == "max_level")
    {
        return ReadDecimal(field, diagnostics, definition.maxLevel);
    }
    if (field.key == "air_capacity")
    {
        return ReadDecimal(field, diagnostics, definition.airCapacity);
    }
    if (field.key == "naval_capacity")
    {
        return ReadDecimal(field, diagnostics, definition.navalCapacity);
    }
    if (field.key == "radar_level")
    {
        return ReadDecimal(field, diagnostics, definition.radarLevel);
    }
    if (field.key == "fort_level")
    {
        return ReadDecimal(field, diagnostics, definition.fortLevel);
    }
    if (field.key == "coastal_fort_level")
    {
        return ReadDecimal(field, diagnostics, definition.coastalFortLevel);
    }
    if (field.key == "local_anti_air")
    {
        return ReadDecimal(field, diagnostics, definition.localAntiAir);
    }
    if (field.key == "local_underground")
    {
        return ReadDecimal(field, diagnostics, definition.localUnderground);
    }
    if (field.key == "infrastructure")
    {
        return ReadDecimal(field, diagnostics, definition.infrastructure);
    }
    if (field.key == "ic")
    {
        return ReadDecimal(field, diagnostics, definition.ic);
    }
    if (field.key == "onmap")
    {
        return ReadBoolean(field, diagnostics, definition.onMap);
    }
    if (field.key == "capital")
    {
        return ReadBoolean(field, diagnostics, definition.capital);
    }
    if (field.key == "visibility")
    {
        return ReadBoolean(field, diagnostics, definition.visibility);
    }
    if (field.key == "port")
    {
        return ReadBoolean(field, diagnostics, definition.port);
    }
    if (field.key == "repair")
    {
        return ReadBoolean(field, diagnostics, definition.repair);
    }
    if (field.key == "orientation")
    {
        return ReadBoolean(field, diagnostics, definition.orientation);
    }
    if (field.key == "show_for_province")
    {
        return ReadBoolean(field, diagnostics, definition.showForProvince);
    }
    if (field.key == "on_completion")
    {
        if (field.valueKind != TokenKind::Identifier)
        {
            diagnostics.Error(
                "hoi3.building.on_completion_invalid",
                "building on_completion must be an identifier",
                field.valueSpan
            );
            return false;
        }
        definition.onCompletion = field.value;
        return true;
    }
    diagnostics.Error(
        "hoi3.building.field_unknown",
        "building field '" + field.key
            + "' is not part of the normalized building form",
        field.keySpan
    );
    return false;
}

bool DeclareBuildings(
    ParseWorkspace& workspace,
    DiagnosticBag& diagnostics,
    content::DefinitionRegistry& definitions
)
{
    for (const ParsedFile& file : workspace.files)
    {
        if (file.result.artifact.type != kBuildingDefinitionDocumentType)
        {
            continue;
        }
        const BuildingDefinitionDocument* document =
            file.result.artifact.As<BuildingDefinitionDocument>();
        if (document == nullptr)
        {
            diagnostics.Error(
                "hoi3.building.artifact_type_mismatch",
                "building parser returned an invalid artifact"
            );
            return false;
        }

        for (const BuildingDefinitionDeclaration& declaration
            : document->declarations)
        {
            content::BuildingDefinition definition;
            definition.id = content::StableBuildingDefinitionId(
                declaration.name
            );
            definition.name = declaration.name;
            definition.origin.virtualPath =
                std::string(file.source.VirtualPath());
            definition.origin.sourceLayer = file.catalog.sourceLayerName;
            definition.origin.line = declaration.nameSpan.begin.line;
            definition.origin.column = declaration.nameSpan.begin.column;

            bool fieldsOk = true;
            for (const BuildingFieldDeclaration& field : declaration.fields)
            {
                if (!ApplyField(field, diagnostics, definition))
                {
                    fieldsOk = false;
                }
            }
            if (!fieldsOk)
            {
                continue;
            }
            if (definitions.Buildings().Declare(std::move(definition))
                != content::BuildingDeclareResult::Added)
            {
                diagnostics.Error(
                    "hoi3.building.declare_failed",
                    "building definition could not be added to the Registry",
                    declaration.nameSpan
                );
            }
        }
    }
    return !diagnostics.HasErrors();
}

}

bool RegisterBuildingDefinitionSlice(
    TemplateRegistry& templates,
    ParserRegistry& parsers,
    Resolver& resolver,
    dillen::compatibility::hoi3::content::DefinitionRegistry& definitions
)
{
    FileTemplate fileTemplate;
    fileTemplate.id = kBuildingDefinitionTemplate;
    fileTemplate.name = "hoi3_building_definition";
    fileTemplate.pattern = "common/buildings.txt";
    fileTemplate.parser = kBuildingDefinitionParser;
    fileTemplate.dialect = kHoi3ClausewitzDialect;
    fileTemplate.priority = 1000;
    if (!templates.Register(std::move(fileTemplate)))
    {
        return false;
    }

    ParserDescriptor parser;
    parser.id = kBuildingDefinitionParser;
    parser.name = "hoi3_building_definition";
    parser.inputDialect = kHoi3ClausewitzDialect;
    parser.outputType = kBuildingDefinitionDocumentType;
    parser.schemaVersion = 1;
    parser.parse = ParseBuildingDefinitions;
    if (!parsers.Register(std::move(parser)))
    {
        templates.Unregister(kBuildingDefinitionTemplate);
        return false;
    }

    // Declare only: a building entry references nothing, so there is no second
    // pass to resolve. Adding an empty one would suggest a dependency this
    // slice does not have.
    ResolutionPassDescriptor declarePass;
    declarePass.id = kBuildingDefinitionDeclarePass;
    declarePass.name = "hoi3_building_definition_declare";
    declarePass.phase = ResolutionPhase::Declare;
    declarePass.priority = -1850;
    declarePass.run = [&definitions](
        ParseWorkspace& workspace,
        DiagnosticBag& diagnostics)
    {
        return DeclareBuildings(workspace, diagnostics, definitions);
    };
    if (!resolver.RegisterPass(std::move(declarePass)))
    {
        parsers.Unregister(kBuildingDefinitionParser);
        templates.Unregister(kBuildingDefinitionTemplate);
        return false;
    }
    return true;
}

}
