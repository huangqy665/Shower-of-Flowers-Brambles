// The building type slice, against the real committed corpus.
//
// This is the first step of memo section 4.8 pulled forward into Phase A: a
// pure static type table, no trigger/effect/AI anywhere in it, imported into
// the Normalized HOI3 Source IR. Nothing here projects onto a Dillen Gameplay
// Contract -- that is deliberately still gated behind section 4.7.
//
// It reads Dillen-Game/common/corpus/hoi3/buildings.txt rather than a fixture,
// because a fixture would only prove the parser agrees with itself. The value
// of this probe is that the real file disagrees with easy assumptions: eleven
// entries share six keys, two more keys appear on most of them, and fourteen
// belong to one or two buildings each. A parser that quietly dropped the
// sparse tail would pass any fixture written from the common case.
#include <algorithm>
#include <cstdint>
#include <optional>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "building_definition.hpp"
#include "building_definition_registry.hpp"
#include "building_definition_slice.hpp"
#include "definition_registry.hpp"
#include "diagnostic.hpp"
#include "file_catalog.hpp"
#include "parser_registry.hpp"
#include "resolver.hpp"
#include "template_registry.hpp"

namespace
{

namespace content = dillen::compatibility::hoi3::content;

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "building slice: " << message << '\n';
        ++failures;
    }
}

}

int main()
{
    namespace fs = std::filesystem;

    // The corpus is mounted the way apps/hoi3_1936_import mounts it, so the
    // virtual path is "common/buildings.txt" and the slice's own file pattern
    // is what selects it. Getting this wrong would classify zero files and
    // every assertion below would vacuously pass, so the count is checked.
    const fs::path corpus =
        fs::path("Dillen-Game") / "common" / "corpus" / "hoi3";
    if (!fs::is_regular_file(corpus / "buildings.txt"))
    {
        std::cerr << "building slice: cannot find "
                  << (corpus / "buildings.txt").string()
                  << " -- run from the repository root\n";
        return 1;
    }

    dillen::parser::TemplateRegistry templates;
    dillen::parser::ParserRegistry parsers;
    dillen::parser::Resolver resolver;
    content::DefinitionRegistry definitions;
    if (!dillen::parser::hoi3::RegisterBuildingDefinitionSlice(
            templates,
            parsers,
            resolver,
            definitions))
    {
        std::cerr << "building slice: registration failed\n";
        return 2;
    }
    templates.Freeze();
    parsers.Freeze();
    resolver.Freeze();

    dillen::parser::DiagnosticBag diagnostics;
    dillen::parser::FileCatalog catalog;
    dillen::parser::SourceLayer layer;
    layer.id = 1;
    layer.name = "common";
    layer.root = corpus;
    layer.priority = 0;
    layer.virtualPrefix = "common";
    if (!catalog.AddLayer(std::move(layer))
        || !catalog.Build(templates, diagnostics))
    {
        std::cerr << "building slice: catalog failed\n";
        return 3;
    }
    if (catalog.ActiveClassifiedFileCount() != 1)
    {
        std::cerr << "building slice: expected exactly one classified file,"
                     " got "
                  << catalog.ActiveClassifiedFileCount()
                  << " -- the file pattern no longer selects buildings.txt\n";
        return 3;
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
        std::cerr << "building slice: import failed\n";
        return 4;
    }

    const content::BuildingDefinitionRegistry& buildings =
        definitions.Buildings();

    // --- every entry the corpus declares arrived --------------------------
    Check(
        buildings.Size() == 11u,
        "expected 11 buildings, got " + std::to_string(buildings.Size())
    );
    for (const char* name : {
             "air_base", "naval_base", "coastal_fort", "land_fort",
             "anti_air", "radar_station", "underground", "nuclear_reactor",
             "rocket_test", "industry", "infra"})
    {
        Check(
            buildings.Find(name) != nullptr,
            std::string("missing building: ") + name
        );
    }

    // --- the six keys every entry carries --------------------------------
    for (const content::BuildingDefinition& building : buildings.All())
    {
        const std::string where = " on " + building.name;
        Check(building.completionSize.has_value(), "no completion_size" + where);
        Check(building.cost.has_value(), "no cost" + where);
        Check(building.time.has_value(), "no time" + where);
        Check(building.maxLevel.has_value(), "no max_level" + where);
        Check(building.onMap.has_value(), "no onmap" + where);
        Check(!building.onCompletion.empty(), "no on_completion" + where);
        Check(
            building.origin.virtualPath == "common/buildings.txt",
            "wrong origin path" + where
        );
        Check(building.origin.line > 0, "no origin line" + where);
    }

    // --- one entry read exactly, typed the way the corpus wrote it -------
    const content::BuildingDefinition* airBase = buildings.Find("air_base");
    if (airBase != nullptr)
    {
        const auto near = [](
            const std::optional<double>& value,
            double expected)
        {
            return value.has_value()
                && value.value() > expected - 0.0005
                && value.value() < expected + 0.0005;
        };
        Check(near(airBase->cost, 4.0), "air_base cost is not 4");
        Check(near(airBase->time, 90.0), "air_base time is not 90");
        Check(near(airBase->maxLevel, 10.0), "air_base max_level is not 10");
        Check(
            near(airBase->airCapacity, 1.0),
            "air_base air_capacity is not 1"
        );
        Check(
            near(airBase->completionSize, 0.13),
            "air_base completion_size is not 0.13"
        );
        Check(
            airBase->capital.value_or(false),
            "air_base capital is not yes"
        );
        Check(
            airBase->onMap.value_or(false),
            "air_base onmap is not yes"
        );
        Check(
            airBase->visibility.value_or(false),
            "air_base visibility is not yes"
        );
        Check(
            airBase->onCompletion == "construction_practical",
            "air_base on_completion is not construction_practical"
        );
        // Absent means absent. air_base declares no naval capacity, and the
        // normalized form has to say that rather than zero -- the whole
        // reason these fields are optional.
        Check(
            !airBase->navalCapacity.has_value(),
            "air_base invented a naval_capacity the corpus never stated"
        );
        Check(
            !airBase->fortLevel.has_value(),
            "air_base invented a fort_level the corpus never stated"
        );
    }
    else
    {
        Check(false, "air_base is missing");
    }

    // --- the sparse tail actually landed ---------------------------------
    //
    // These are the fourteen keys that belong to one or two buildings. Each
    // is checked on the building that carries it, because dropping any of
    // them would still leave the six universal keys looking perfect.
    const auto sparse = [&](
        const char* name,
        bool present,
        const char* field)
    {
        Check(
            present,
            std::string("building ") + name + " lost its " + field
        );
    };
    if (const content::BuildingDefinition* it = buildings.Find("naval_base"))
    {
        sparse("naval_base", it->navalCapacity.has_value(), "naval_capacity");
        sparse("naval_base", it->port.has_value(), "port");
    }
    if (const content::BuildingDefinition* it = buildings.Find("land_fort"))
    {
        sparse("land_fort", it->fortLevel.has_value(), "fort_level");
    }
    if (const content::BuildingDefinition* it = buildings.Find("coastal_fort"))
    {
        sparse(
            "coastal_fort",
            it->coastalFortLevel.has_value(),
            "coastal_fort_level"
        );
    }
    if (const content::BuildingDefinition* it = buildings.Find("anti_air"))
    {
        sparse("anti_air", it->localAntiAir.has_value(), "local_anti_air");
    }
    if (const content::BuildingDefinition* it = buildings.Find("radar_station"))
    {
        sparse("radar_station", it->radarLevel.has_value(), "radar_level");
    }
    if (const content::BuildingDefinition* it = buildings.Find("underground"))
    {
        sparse(
            "underground",
            it->localUnderground.has_value(),
            "local_underground"
        );
    }
    if (const content::BuildingDefinition* it = buildings.Find("industry"))
    {
        sparse("industry", it->ic.has_value(), "ic");
    }
    if (const content::BuildingDefinition* it = buildings.Find("infra"))
    {
        sparse("infra", it->infrastructure.has_value(), "infrastructure");
    }

    // --- nothing was silently dropped ------------------------------------
    //
    // The registry count and the per-entry checks above both pass if a key
    // the corpus carries were classified into the wrong field. This counts
    // the values that arrived and compares against the key total counted
    // directly out of the corpus file: 22 distinct keys, 99 occurrences
    // (`grep -cE '^[[:space:]]+[a-z_]+ =' buildings.txt`).
    std::size_t values = 0;
    for (const content::BuildingDefinition& building : buildings.All())
    {
        values += building.completionSize.has_value() ? 1u : 0u;
        values += building.cost.has_value() ? 1u : 0u;
        values += building.time.has_value() ? 1u : 0u;
        values += building.maxLevel.has_value() ? 1u : 0u;
        values += building.onMap.has_value() ? 1u : 0u;
        values += building.onCompletion.empty() ? 0u : 1u;
        values += building.capital.has_value() ? 1u : 0u;
        values += building.visibility.has_value() ? 1u : 0u;
        values += building.port.has_value() ? 1u : 0u;
        values += building.repair.has_value() ? 1u : 0u;
        values += building.orientation.has_value() ? 1u : 0u;
        values += building.showForProvince.has_value() ? 1u : 0u;
        values += building.damageFactor.has_value() ? 1u : 0u;
        values += building.airCapacity.has_value() ? 1u : 0u;
        values += building.navalCapacity.has_value() ? 1u : 0u;
        values += building.radarLevel.has_value() ? 1u : 0u;
        values += building.fortLevel.has_value() ? 1u : 0u;
        values += building.coastalFortLevel.has_value() ? 1u : 0u;
        values += building.localAntiAir.has_value() ? 1u : 0u;
        values += building.localUnderground.has_value() ? 1u : 0u;
        values += building.infrastructure.has_value() ? 1u : 0u;
        values += building.ic.has_value() ? 1u : 0u;
    }
    Check(
        values == 99u,
        "expected 99 field values across the corpus, carried "
            + std::to_string(values)
            + " -- a key was dropped or classified twice"
    );

    if (failures != 0)
    {
        std::cerr << "building slice: " << failures << " check(s) failed\n";
        return 5;
    }
    std::cout << "building slice: passed (" << buildings.Size()
              << " buildings, " << values << " field values)\n";
    return 0;
}
