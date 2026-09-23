// The whole of memo section 4.8 step 3, end to end, in one probe.
//
//   real corpus bytes
//     -> HOI3 parser
//     -> Normalized HOI3 Source IR
//     -> projection to Dillen authoring text
//     -> Authoring pipeline (Schema, Package, Ruleset)
//     -> Frozen Runtime Catalog
//
// building_definition_slice_probe already proves the first half reads the
// corpus faithfully. This one proves the projection does not lose or invent
// anything on the way out, and that the result is something the static
// Definition pipeline actually compiles -- which is the reason this step was
// pulled forward ahead of section 4.7 at all.
//
// Nothing here touches a Gameplay Contract. The output is static data.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "authoring_pipeline.hpp"
#include "building_definition.hpp"
#include "building_definition_registry.hpp"
#include "building_definition_slice.hpp"
#include "definition_registry.hpp"
#include "diagnostic.hpp"
#include "file_catalog.hpp"
#include "hoi3_static_rules_emitter.hpp"
#include "package_content_digest.hpp"
#include "parser_registry.hpp"
#include "resolver.hpp"
#include "template_registry.hpp"

namespace
{

namespace content = dillen::compatibility::hoi3::content;
namespace worldbuilder = dillen::compatibility::hoi3::worldbuilder;

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "static rules projection: " << message << '\n';
        ++failures;
    }
}

bool WriteText(
    const std::filesystem::path& path,
    const std::string& text
)
{
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error)
    {
        return false;
    }
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(
        text.data(),
        static_cast<std::streamsize>(text.size())
    );
    return stream.good();
}

}

int main()
{
    namespace fs = std::filesystem;

    // ---- 1. import the real corpus --------------------------------------
    const fs::path corpus =
        fs::path("Dillen-Game") / "common" / "corpus" / "hoi3";
    if (!fs::is_regular_file(corpus / "buildings.txt"))
    {
        std::cerr << "static rules projection: cannot find the corpus"
                     " -- run from the repository root\n";
        return 1;
    }

    dillen::parser::TemplateRegistry corpusTemplates;
    dillen::parser::ParserRegistry corpusParsers;
    dillen::parser::Resolver corpusResolver;
    content::DefinitionRegistry definitions;
    if (!dillen::parser::hoi3::RegisterBuildingDefinitionSlice(
            corpusTemplates,
            corpusParsers,
            corpusResolver,
            definitions))
    {
        std::cerr << "static rules projection: slice registration failed\n";
        return 2;
    }
    corpusTemplates.Freeze();
    corpusParsers.Freeze();
    corpusResolver.Freeze();

    dillen::parser::DiagnosticBag corpusDiagnostics;
    dillen::parser::FileCatalog corpusCatalog;
    dillen::parser::SourceLayer corpusLayer;
    corpusLayer.id = 1;
    corpusLayer.name = "common";
    corpusLayer.root = corpus;
    corpusLayer.priority = 0;
    corpusLayer.virtualPrefix = "common";
    dillen::parser::ParseWorkspace corpusWorkspace;
    if (!corpusCatalog.AddLayer(std::move(corpusLayer))
        || !corpusCatalog.Build(corpusTemplates, corpusDiagnostics)
        || !corpusCatalog.Parse(
            corpusParsers, corpusWorkspace, corpusDiagnostics)
        || !corpusResolver.Resolve(corpusWorkspace, corpusDiagnostics))
    {
        for (const dillen::parser::Diagnostic& diagnostic
            : corpusDiagnostics.All())
        {
            std::cerr << dillen::parser::FormatDiagnostic(diagnostic) << '\n';
        }
        std::cerr << "static rules projection: corpus import failed\n";
        return 3;
    }

    const std::size_t importedBuildings = definitions.Buildings().Size();
    std::uint32_t importedFields = 0;
    for (const content::BuildingDefinition& building
        : definitions.Buildings().All())
    {
        importedFields += building.completionSize.has_value() ? 1u : 0u;
        importedFields += building.cost.has_value() ? 1u : 0u;
        importedFields += building.time.has_value() ? 1u : 0u;
        importedFields += building.maxLevel.has_value() ? 1u : 0u;
        importedFields += building.onMap.has_value() ? 1u : 0u;
        importedFields += building.onCompletion.empty() ? 0u : 1u;
        importedFields += building.capital.has_value() ? 1u : 0u;
        importedFields += building.visibility.has_value() ? 1u : 0u;
        importedFields += building.port.has_value() ? 1u : 0u;
        importedFields += building.repair.has_value() ? 1u : 0u;
        importedFields += building.orientation.has_value() ? 1u : 0u;
        importedFields += building.showForProvince.has_value() ? 1u : 0u;
        importedFields += building.damageFactor.has_value() ? 1u : 0u;
        importedFields += building.airCapacity.has_value() ? 1u : 0u;
        importedFields += building.navalCapacity.has_value() ? 1u : 0u;
        importedFields += building.radarLevel.has_value() ? 1u : 0u;
        importedFields += building.fortLevel.has_value() ? 1u : 0u;
        importedFields += building.coastalFortLevel.has_value() ? 1u : 0u;
        importedFields += building.localAntiAir.has_value() ? 1u : 0u;
        importedFields += building.localUnderground.has_value() ? 1u : 0u;
        importedFields += building.infrastructure.has_value() ? 1u : 0u;
        importedFields += building.ic.has_value() ? 1u : 0u;
    }

    // ---- 2. project it --------------------------------------------------
    const fs::path outputRoot = fs::temp_directory_path()
        / ("project_dillen_static_rules_"
            + std::to_string(
                std::chrono::steady_clock::now()
                    .time_since_epoch()
                    .count()));
    worldbuilder::Hoi3StaticRulesOptions options;
    options.root = outputRoot;
    const worldbuilder::Hoi3StaticRulesReport emitted =
        worldbuilder::EmitHoi3StaticRules(definitions, options);
    if (!emitted)
    {
        std::cerr << "static rules projection: emit failed: "
                  << emitted.message << '\n';
        return 4;
    }

    // Nothing lost, nothing invented: the projection wrote exactly the field
    // values the corpus carried.
    Check(
        emitted.buildings == importedBuildings,
        "projected " + std::to_string(emitted.buildings)
            + " buildings from " + std::to_string(importedBuildings)
    );
    Check(
        emitted.buildingFields == importedFields,
        "projected " + std::to_string(emitted.buildingFields)
            + " field values from " + std::to_string(importedFields)
            + " -- the projection lost or invented data"
    );

    // ---- 3. compile the emitted text ------------------------------------
    //
    // A Root Ruleset is written by hand here rather than emitted, because
    // selecting Definitions is a content decision and this probe is about the
    // projection. Two of the eleven are named on purpose: the rest must then
    // stay out of the Catalog, which is the closure still doing its job on
    // machine-generated content.
    const std::string rulesetName = "dillen.rules.hoi3_probe_root";
    const std::string ruleset =
        "root_ruleset = {\n"
        "    name = " + rulesetName + "\n"
        "    version = 1\n"
        "\n"
        "    required_packages = {\n"
        "        requirement = {\n"
        "            name = " + options.contractPackageName + "\n"
        "            minimum_major = 1\n"
        "            minimum_minor = 0\n"
        "            minimum_patch = 0\n"
        "            maximum_major = 2\n"
        "            maximum_minor = 0\n"
        "            maximum_patch = 0\n"
        "        }\n"
        "        requirement = {\n"
        "            name = " + options.contentPackageName + "\n"
        "            minimum_major = 1\n"
        "            minimum_minor = 0\n"
        "            minimum_patch = 0\n"
        "            maximum_major = 2\n"
        "            maximum_minor = 0\n"
        "            maximum_patch = 0\n"
        "        }\n"
        // The Root Ruleset's own Source Layer has to carry its own Package
        // and name it here (DILLEN_AUTHORING.md 1.1), or the layer is not in
        // the resolved Package Lock and nothing in it is owned.
        "        requirement = {\n"
        "            name = dillen.rules.hoi3_probe\n"
        "            minimum_major = 1\n"
        "            minimum_minor = 0\n"
        "            minimum_patch = 0\n"
        "            maximum_major = 2\n"
        "            maximum_minor = 0\n"
        "            maximum_patch = 0\n"
        "        }\n"
        "    }\n"
        "\n"
        "    required_static_definitions = {\n"
        "        requirement = {\n"
        "            type = " + options.buildingSchemaName + "\n"
        "            name = " + options.buildingNamePrefix + "air_base\n"
        "        }\n"
        "        requirement = {\n"
        "            type = " + options.buildingSchemaName + "\n"
        "            name = " + options.buildingNamePrefix + "infra\n"
        "        }\n"
        "    }\n"
        "}\n";
    // The Ruleset lives in its own layer with its own Package, because a
    // Source Layer must hold exactly one manifest and the two emitted layers
    // already have theirs.
    const fs::path rulesetRoot = outputRoot / "rules" / "probe";
    if (!WriteText(rulesetRoot / "rulesets" / "probe.druleset", ruleset))
    {
        std::cerr << "static rules projection: could not write the Ruleset\n";
        return 5;
    }

    dillen::authoring::AuthoringLaunchSelection selection;
    selection.root = {
        dillen::kernel::StableRulesetId(rulesetName),
        rulesetName,
        1
    };
    dillen::authoring::AuthoringSession session(std::move(selection));
    dillen::parser::TemplateRegistry templates;
    dillen::parser::ParserRegistry parsers;
    dillen::parser::Resolver resolver;
    if (!session.Register(templates, parsers, resolver))
    {
        std::cerr << "static rules projection: authoring registration"
                     " failed\n";
        return 6;
    }
    templates.Freeze();
    parsers.Freeze();
    resolver.Freeze();

    // The probe Package's own digest has to be computed over what was just
    // written, so it is filled in after the Ruleset text exists.
    dillen::parser::DiagnosticBag probeDigestDiagnostics;
    {
        dillen::parser::FileCatalog digestCatalog;
        if (!digestCatalog.AddLayer({1, "probe", rulesetRoot, 0, {}})
            || !digestCatalog.Build(templates, probeDigestDiagnostics))
        {
            std::cerr << "static rules projection: probe digest catalog"
                         " failed\n";
            return 7;
        }
        dillen::parser::ParseWorkspace digestWorkspace;
        if (!digestCatalog.Parse(
                parsers, digestWorkspace, probeDigestDiagnostics))
        {
            std::cerr << "static rules projection: probe digest parse"
                         " failed\n";
            return 7;
        }
        std::vector<dillen::kernel::PackageContentSource> sources;
        for (const dillen::parser::ParsedFile& file : digestWorkspace.files)
        {
            sources.push_back({
                file.catalog.virtualPath,
                file.source.Bytes()
            });
        }
        const std::string digest =
            dillen::kernel::ComputePackageContentDigest(std::move(sources));
        const std::string manifest =
            "package_manifest = {\n"
            "    name = dillen.rules.hoi3_probe\n"
            "    version_major = 1\n"
            "    version_minor = 0\n"
            "    version_patch = 0\n"
            "    role = content\n"
            "    content_digest = \"" + digest + "\"\n"
            "    load_priority = 20\n"
            "}\n";
        if (!WriteText(
                rulesetRoot / "packages" / "probe.dpackage",
                manifest))
        {
            std::cerr << "static rules projection: could not write the probe"
                         " manifest\n";
            return 7;
        }
    }

    dillen::parser::DiagnosticBag diagnostics;
    dillen::parser::FileCatalog catalog;
    const bool mounted =
        catalog.AddLayer({
            1,
            "rules_contracts",
            outputRoot / "rules" / "contracts",
            0,
            {}})
        && catalog.AddLayer({
            2,
            "rules_content",
            outputRoot / "rules" / "hoi3",
            10,
            {}})
        && catalog.AddLayer({3, "rules_probe", rulesetRoot, 20, {}});
    if (!mounted || !catalog.Build(templates, diagnostics))
    {
        std::cerr << "static rules projection: catalog failed\n";
        return 8;
    }

    dillen::parser::ParseWorkspace workspace;
    if (!catalog.Parse(parsers, workspace, diagnostics)
        || !resolver.Resolve(workspace, diagnostics))
    {
        for (const dillen::parser::Diagnostic& diagnostic
            : diagnostics.All())
        {
            std::cerr << dillen::parser::FormatDiagnostic(diagnostic) << '\n';
        }
        std::cerr << "static rules projection: the emitted authoring text"
                     " does not compile\n";
        return 9;
    }

    // ---- 4. the Definitions arrived, typed, with absence preserved ------
    const dillen::kernel::StaticDefinitionTypeId buildingType =
        dillen::kernel::StableStaticDefinitionTypeId(
            options.buildingSchemaName);
    const dillen::kernel::StaticDefinitionRegistry& registry =
        session.StaticDefinitions();
    Check(
        registry.Size() == importedBuildings,
        "the authoring Registry holds " + std::to_string(registry.Size())
            + " Definitions, expected " + std::to_string(importedBuildings)
    );

    const dillen::kernel::StaticDefinition* airBase = registry.Find(
        buildingType,
        options.buildingNamePrefix + "air_base"
    );
    if (airBase != nullptr)
    {
        const auto number = [airBase](
            const std::string& field,
            double expected)
        {
            const auto entry = airBase->fields.find(field);
            if (entry == airBase->fields.end())
            {
                return false;
            }
            if (const auto* whole =
                std::get_if<std::int64_t>(&entry->second.data))
            {
                return static_cast<double>(*whole) > expected - 0.0005
                    && static_cast<double>(*whole) < expected + 0.0005;
            }
            const auto* real = std::get_if<double>(&entry->second.data);
            return real != nullptr
                && *real > expected - 0.0005
                && *real < expected + 0.0005;
        };
        Check(number("cost", 4.0), "air_base cost did not survive projection");
        Check(number("time", 90.0), "air_base time did not survive");
        Check(
            number("completion_size", 0.13),
            "air_base completion_size did not survive -- a decimal was"
            " reformatted or rounded"
        );
        Check(
            number("air_capacity", 1.0),
            "air_base air_capacity did not survive"
        );
        const auto onCompletion = airBase->fields.find("on_completion");
        Check(
            onCompletion != airBase->fields.end()
                && std::get_if<std::string>(&onCompletion->second.data)
                    != nullptr
                && *std::get_if<std::string>(&onCompletion->second.data)
                    == "construction_practical",
            "air_base on_completion did not survive"
        );
        // The point of the whole optional-field design: air_base states no
        // naval_capacity, so the compiled Definition must not have one. A
        // frequency-derived default would show up right here.
        Check(
            airBase->fields.find("naval_capacity") == airBase->fields.end(),
            "the projection invented a naval_capacity for air_base"
        );
        Check(
            airBase->fields.find("fort_level") == airBase->fields.end(),
            "the projection invented a fort_level for air_base"
        );
    }
    else
    {
        Check(false, "air_base did not survive the projection");
    }

    // `infra` is the fractional-cost building. If anything narrowed cost to an
    // integer anywhere along the way, 0.5 is what breaks.
    const dillen::kernel::StaticDefinition* infra = registry.Find(
        buildingType,
        options.buildingNamePrefix + "infra"
    );
    if (infra != nullptr)
    {
        const auto cost = infra->fields.find("cost");
        const auto* real = cost == infra->fields.end()
            ? nullptr
            : std::get_if<double>(&cost->second.data);
        Check(
            real != nullptr && *real > 0.4995 && *real < 0.5005,
            "infra cost 0.5 did not survive as a decimal -- something"
            " narrowed a numeric field to an integer"
        );
        Check(
            infra->fields.find("capital") == infra->fields.end(),
            "the projection gave infra a capital flag the corpus never"
            " stated"
        );
    }
    else
    {
        Check(false, "infra did not survive the projection");
    }

    // ---- 5. the closure still prunes machine-generated content ----------
    const dillen::kernel::FrozenRuntimeCatalog& frozen =
        session.RuntimeCatalog();
    const auto inCatalog = [&](const std::string& suffix)
    {
        return frozen.FindStaticDefinition(
            dillen::kernel::StableStaticDefinitionId(
                buildingType,
                options.buildingNamePrefix + suffix)) != nullptr;
    };
    Check(inCatalog("air_base"), "a selected building was pruned");
    Check(inCatalog("infra"), "a selected building was pruned");
    Check(
        !inCatalog("naval_base") && !inCatalog("industry")
            && !inCatalog("nuclear_reactor"),
        "an unselected building entered the build -- the closure stopped"
        " pruning generated content"
    );

    std::error_code cleanup;
    fs::remove_all(outputRoot, cleanup);

    if (failures != 0)
    {
        std::cerr << "static rules projection: " << failures
                  << " check(s) failed\n";
        return 10;
    }
    std::cout << "static rules projection: passed ("
              << emitted.buildings << " buildings, "
              << emitted.buildingFields << " field values, "
              << emitted.files << " files)\n";
    return 0;
}
