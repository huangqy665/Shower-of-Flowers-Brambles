// The intelligence reference mechanism, section 4.7's second domain.
//
// Politics proved static Definition tables, eligibility, periodic change, a
// state switch and a Capability chain. This domain is here for the two axes
// that one did not touch, and the probe is built around them:
//
//   Restricted Query / layered visibility -- two missions run the IDENTICAL
//     algorithm over the IDENTICAL dossier table and see different sets,
//     because a Scope filter compares each row's clearance against the
//     mission's. That comparison is the whole of the restriction: nothing
//     hands either mission a curated list. Asserting both counts from one
//     program is what makes the tiers real rather than a flag.
//
//   Subject-target relation -- the targets are reached by traversing
//     `watches` from the agency, so the two missions also differ in how many
//     targets they touch without either naming one.
//
// Plus the mission lifecycle reaching a terminal state, and the result
// arriving at a provider the mission never names.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "authoring_pipeline.hpp"
#include "diagnostic.hpp"
#include "file_catalog.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "parser_registry.hpp"
#include "resolver.hpp"
#include "template_registry.hpp"

namespace {

using namespace dillen;

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "espionage reference: " << message << '\n';
        ++failures;
    }
}

std::int64_t Whole(const kernel::MechanismValue& value)
{
    const auto* whole = std::get_if<std::int64_t>(&value.data);
    return whole == nullptr ? -1 : *whole;
}

bool NearTo(const kernel::MechanismValue& value, double expected)
{
    if (const auto* real = std::get_if<double>(&value.data))
    {
        return *real > expected - 0.0005 && *real < expected + 0.0005;
    }
    if (const auto* whole = std::get_if<std::int64_t>(&value.data))
    {
        const double widened = static_cast<double>(*whole);
        return widened > expected - 0.0005 && widened < expected + 0.0005;
    }
    return false;
}

}

int main()
{
    namespace fs = std::filesystem;

    const fs::path root = fs::path("Dillen-Game") / "espionage";
    if (!fs::is_directory(root))
    {
        std::cerr << "espionage reference: cannot find " << root.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    const std::string rulesetName = "dillen.espionage.root";
    authoring::AuthoringLaunchSelection selection;
    selection.root = {kernel::StableRulesetId(rulesetName), rulesetName, 1};
    authoring::AuthoringSession session(std::move(selection));

    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::Resolver resolver;
    if (!session.Register(templates, parsers, resolver))
    {
        std::cerr << "espionage reference: registration failed\n";
        return 2;
    }
    templates.Freeze();
    parsers.Freeze();
    resolver.Freeze();

    parser::DiagnosticBag diagnostics;
    parser::FileCatalog catalog;
    const bool mounted =
        catalog.AddLayer({1, "espionage_contracts", root / "contracts", 0, {}})
        && catalog.AddLayer({2, "espionage_mechanism", root / "mechanism", 10, {}})
        && catalog.AddLayer({3, "espionage_content", root / "content", 20, {}});
    if (!mounted || !catalog.Build(templates, diagnostics))
    {
        std::cerr << "espionage reference: catalog failed\n";
        return 3;
    }

    parser::ParseWorkspace workspace;
    if (!catalog.Parse(parsers, workspace, diagnostics)
        || !resolver.Resolve(workspace, diagnostics))
    {
        for (const parser::Diagnostic& diagnostic : diagnostics.All())
        {
            std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
        }
        std::cerr << "espionage reference: the Packages do not load\n";
        return 4;
    }

    const kernel::FrozenRuntimeCatalog& frozen = session.RuntimeCatalog();

    // The whole dossier table is in the build -- the restriction is applied
    // by the query, not by pruning the data. If this were 2, the probe below
    // would be measuring the wrong thing.
    const kernel::StaticDefinitionTypeId dossierType =
        kernel::StableStaticDefinitionTypeId("dillen.espionage.dossier");
    std::size_t dossiers = 0;
    for (const kernel::CompiledStaticDefinition& definition
        : frozen.StaticDefinitions())
    {
        dossiers += definition.type == dossierType ? 1u : 0u;
    }
    Check(
        dossiers == 4u,
        "expected all 4 dossiers in the build, got "
            + std::to_string(dossiers)
            + " -- visibility must be restricted by the query, not by"
              " withholding the data"
    );

    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(frozen, world, initialReport))
    {
        std::cerr << "espionage reference: initial world build failed\n";
        return 5;
    }
    runtime::KernelRuntime runtime(world, frozen);

    const kernel::MechanismTypeId missionType =
        kernel::StableMechanismTypeId("dillen.espionage.mission");
    const kernel::MechanismDefinitionId deepSurvey =
        kernel::StableMechanismDefinitionId(
            missionType, "dillen.espionage.deep_survey");
    const kernel::MechanismDefinitionId borderWatch =
        kernel::StableMechanismDefinitionId(
            missionType, "dillen.espionage.border_watch");
    const kernel::MechanismDefinitionId findingsDesk =
        kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId("dillen.espionage.analyst"),
            "dillen.espionage.findings_desk");

    const auto fieldOf = [&](
        kernel::MechanismDefinitionId definition,
        const char* field) -> kernel::MechanismValue
    {
        const std::optional<kernel::MechanismFieldSlotId> slot =
            frozen.ResolveDefinitionFieldSlot(definition, field);
        if (!slot)
        {
            return {};
        }
        for (const auto& entry : world.Mechanisms().All())
        {
            if (entry.second.definition != definition)
            {
                continue;
            }
            if (slot->value < entry.second.values.size())
            {
                return entry.second.values[slot->value];
            }
        }
        return {};
    };
    const auto lifecycleOf = [&](kernel::MechanismDefinitionId definition)
    {
        for (const auto& entry : world.Mechanisms().All())
        {
            if (entry.second.definition == definition)
            {
                return entry.second.lifecycle;
            }
        }
        return kernel::MechanismLifecycleState::Created;
    };

    for (std::uint64_t tick = 1; tick <= 5; ++tick)
    {
        if (!runtime.RunTick(tick))
        {
            std::cerr << "espionage reference: tick " << tick << " failed\n";
            return 6;
        }
        if (runtime.LastTickAlgorithms().FailedCount() != 0
            || runtime.LastCreateAlgorithms().FailedCount() != 0
            || runtime.LastEventAlgorithms().FailedCount() != 0)
        {
            std::cerr << "espionage reference: an Algorithm faulted on tick "
                      << tick << '\n';
            return 6;
        }
    }

    // --- layered visibility ----------------------------------------------
    //
    // Two cycles ran before each mission completed. Clearances 0..3 against
    // dossier tiers 0,1,2,3:
    //   deep_survey  (clearance 3) sees all four  -> 4 per cycle, 8 total
    //   border_watch (clearance 1) sees two       -> 2 per cycle, 4 total
    // Same program, same table. The difference is the filter.
    Check(
        Whole(fieldOf(deepSurvey, "visible")) == 8,
        "the clearance-3 mission saw "
            + std::to_string(Whole(fieldOf(deepSurvey, "visible")))
            + " dossiers over two cycles, expected 8"
    );
    Check(
        Whole(fieldOf(borderWatch, "visible")) == 4,
        "the clearance-1 mission saw "
            + std::to_string(Whole(fieldOf(borderWatch, "visible")))
            + " dossiers over two cycles, expected 4 -- if this equals the"
              " clearance-3 count the filter is not restricting anything"
    );
    // Weights, not just counts: seeing the right NUMBER of the wrong rows
    // would pass the checks above. 1+2+4+8 = 15 per cycle against 1+2 = 3.
    Check(
        NearTo(fieldOf(deepSurvey, "collected"), 30.0),
        "the clearance-3 mission collected the wrong dossiers"
    );
    Check(
        NearTo(fieldOf(borderWatch, "collected"), 6.0),
        "the clearance-1 mission collected the wrong dossiers -- it reached"
        " rows above its tier"
    );

    // --- subject-target relation traversal -------------------------------
    //
    // northward watches two targets, southward one. Two cycles each.
    Check(
        Whole(fieldOf(deepSurvey, "targets_seen")) == 4,
        "the two-target agency traversed "
            + std::to_string(Whole(fieldOf(deepSurvey, "targets_seen")))
            + " edges over two cycles, expected 4"
    );
    Check(
        Whole(fieldOf(borderWatch, "targets_seen")) == 2,
        "the one-target agency traversed "
            + std::to_string(Whole(fieldOf(borderWatch, "targets_seen")))
            + " edges over two cycles, expected 2"
    );
    // The effect landed on the watched Entity, which is what makes this a
    // subject-target mechanism rather than a counter.
    const kernel::EntityId foundry = kernel::StableEntityId(
        kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId("dillen.espionage.target"),
            "dillen.espionage.foundry"
        )
    );
    const std::optional<kernel::ComponentFieldSlotId> alertedSlot =
        frozen.ResolveComponentFieldSlot(
            kernel::StableComponentTypeId("dillen.espionage.cover"),
            1,
            "alerted"
        );
    bool foundryAlerted = false;
    if (alertedSlot)
    {
        const world::ComponentRecord* cover = world.Components().Find(
            foundry,
            kernel::StableComponentTypeId("dillen.espionage.cover")
        );
        if (cover != nullptr && alertedSlot->value < cover->values.size())
        {
            const auto* flag = std::get_if<bool>(
                &cover->values[alertedSlot->value].data);
            foundryAlerted = flag != nullptr && *flag;
        }
    }
    Check(
        foundryAlerted,
        "the watched target was never alerted -- the traversal did not reach"
        " the Entity's own Component"
    );

    // --- mission lifecycle ------------------------------------------------
    Check(
        lifecycleOf(deepSurvey) == kernel::MechanismLifecycleState::Completed
            && lifecycleOf(borderWatch)
                == kernel::MechanismLifecycleState::Completed,
        "a mission did not reach a terminal lifecycle state"
    );
    // The terminal state is what stops the work, so the counters above must
    // not have kept climbing over ticks 4 and 5.
    Check(
        Whole(fieldOf(deepSurvey, "cycles")) == 2
            && Whole(fieldOf(borderWatch, "cycles")) == 2,
        "a completed mission kept running"
    );

    // --- the result reached a provider the mission never named ------------
    Check(
        Whole(fieldOf(findingsDesk, "filed")) == 2,
        "the analyst filed "
            + std::to_string(Whole(fieldOf(findingsDesk, "filed")))
            + " findings, expected 2 -- one per completed mission"
    );
    const kernel::MechanismValue lastWeight =
        fieldOf(findingsDesk, "last_weight");
    Check(
        NearTo(lastWeight, 30.0) || NearTo(lastWeight, 6.0),
        "the analyst's last_weight matches neither mission's collection --"
        " the payload did not survive the Capability path"
    );

    if (failures != 0)
    {
        std::cerr << "espionage reference: " << failures
                  << " check(s) failed\n";
        return 7;
    }
    std::cout << "espionage reference: passed (4 dossiers, clearance 3 saw "
              << Whole(fieldOf(deepSurvey, "visible")) << " and clearance 1 saw "
              << Whole(fieldOf(borderWatch, "visible")) << ", "
              << Whole(fieldOf(findingsDesk, "filed")) << " findings filed)\n";
    return 0;
}
