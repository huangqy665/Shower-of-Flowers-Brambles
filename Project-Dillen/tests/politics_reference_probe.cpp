// The politics reference mechanism, section 4.7's first domain.
//
// Section 4.7 asks each domain for a Contract Package, a replaceable
// Mechanism Package and a Content/Spawn sample, and it names the five things
// politics has to prove. This probe drives the real Packages under
// Dillen-Game/politics and checks each of the five by reading world state
// after ticking -- not by checking that loading succeeded.
//
// The acceptance rule it is really defending is the other one: "若任何模板必须
// 要求 Kernel 识别'科技''国家''外交''战区'等名字，则本阶段失败". Nothing below
// asks the Kernel about a political word. Every political meaning lives in the
// Contract and Content Packages; what the Kernel sees is a Mechanism reading
// typed Static Definitions, comparing fields, writing its own state and
// raising a Capability whose provider it never names.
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
        std::cerr << "politics reference: " << message << '\n';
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

    const fs::path root = fs::path("Dillen-Game") / "politics";
    if (!fs::is_directory(root))
    {
        std::cerr << "politics reference: cannot find " << root.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    const std::string rulesetName = "dillen.politics.root";
    authoring::AuthoringLaunchSelection selection;
    selection.root = {kernel::StableRulesetId(rulesetName), rulesetName, 1};
    authoring::AuthoringSession session(std::move(selection));

    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::Resolver resolver;
    if (!session.Register(templates, parsers, resolver))
    {
        std::cerr << "politics reference: registration failed\n";
        return 2;
    }
    templates.Freeze();
    parsers.Freeze();
    resolver.Freeze();

    parser::DiagnosticBag diagnostics;
    parser::FileCatalog catalog;
    const bool mounted =
        catalog.AddLayer({1, "politics_contracts", root / "contracts", 0, {}})
        && catalog.AddLayer({2, "politics_mechanism", root / "mechanism", 10, {}})
        && catalog.AddLayer({3, "politics_content", root / "content", 20, {}});
    if (!mounted || !catalog.Build(templates, diagnostics))
    {
        std::cerr << "politics reference: catalog failed\n";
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
        std::cerr << "politics reference: the Packages do not load\n";
        return 4;
    }

    const kernel::FrozenRuntimeCatalog& frozen = session.RuntimeCatalog();

    // --- 1. Definitions: three types, reached without being named --------
    //
    // The Ruleset names no Static Definition. Four laws, two institutions and
    // three offices are in the build because Algorithms declared they iterate
    // those types.
    const auto definitionCount = [&](const char* typeName)
    {
        const kernel::StaticDefinitionTypeId type =
            kernel::StableStaticDefinitionTypeId(typeName);
        std::size_t count = 0;
        for (const kernel::CompiledStaticDefinition& definition
            : frozen.StaticDefinitions())
        {
            count += definition.type == type ? 1u : 0u;
        }
        return count;
    };
    Check(
        definitionCount("dillen.politics.law") == 4u,
        "expected 4 law Definitions in the build, got "
            + std::to_string(definitionCount("dillen.politics.law"))
    );
    Check(
        definitionCount("dillen.politics.office") == 3u,
        "expected 3 office Definitions, got "
            + std::to_string(definitionCount("dillen.politics.office"))
    );
    // The institution table is reached only through the laws' typed
    // references, never iterated -- so it proves reference closure rather
    // than type closure.
    Check(
        definitionCount("dillen.politics.institution") == 2u,
        "expected 2 institution Definitions reached through law references,"
        " got "
            + std::to_string(definitionCount("dillen.politics.institution"))
    );

    world::AuthoritativeWorld world;
    world::InitialWorldBuildReport initialReport;
    if (!world::InitialWorldBuilder{}.Build(frozen, world, initialReport))
    {
        std::cerr << "politics reference: initial world build failed\n";
        return 5;
    }
    runtime::KernelRuntime runtime(world, frozen);

    const kernel::MechanismDefinitionId legislatureId =
        kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId("dillen.politics.legislature"),
            "dillen.politics.aurelia_legislature"
        );
    const kernel::MechanismDefinitionId registerId =
        kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId("dillen.politics.register"),
            "dillen.politics.law_register"
        );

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

    // Tick 1 creates both instances and runs the first session.
    for (std::uint64_t tick = 1; tick <= 6; ++tick)
    {
        if (!runtime.RunTick(tick))
        {
            std::cerr << "politics reference: tick " << tick << " failed\n";
            return 6;
        }
        if (runtime.LastTickAlgorithms().FailedCount() != 0
            || runtime.LastCreateAlgorithms().FailedCount() != 0
            || runtime.LastEventAlgorithms().FailedCount() != 0)
        {
            std::cerr << "politics reference: an Algorithm faulted on tick "
                      << tick << '\n';
            return 6;
        }
    }

    // --- 2. Periodic change ----------------------------------------------
    //
    // Authority accrues 5.0 per session from the office table (3.0 + 1.5 +
    // 0.5), and sessions stop at the limit. Three sessions ran before the
    // switch, so 15.0 accrued and no more.
    Check(
        Whole(fieldOf(legislatureId, "sessions")) == 3,
        "sessions is " + std::to_string(
            Whole(fieldOf(legislatureId, "sessions")))
            + ", expected 3 -- periodic accrual or the state switch is wrong"
    );
    Check(
        NearTo(fieldOf(legislatureId, "authority"), 15.0),
        "authority did not accrue 5.0 per session from the office table"
    );

    // --- 3. The state switch ---------------------------------------------
    //
    // Ticks 4 to 6 ran with the body adjourned. If the gate did not hold,
    // sessions and authority above would have kept climbing.
    const kernel::MechanismValue adjourned =
        fieldOf(legislatureId, "adjourned");
    const bool* adjournedFlag = std::get_if<bool>(&adjourned.data);
    Check(
        adjournedFlag != nullptr && *adjournedFlag,
        "the body never adjourned"
    );

    // --- 4. Eligibility ---------------------------------------------------
    //
    // Costs are 2.0, 4.5, 9.0 and 25.0 against 5.0 accruing per session, so
    // the affordable set grows: session 1 (5.0) admits two laws, session 2
    // (10.0) admits three, session 3 (15.0) still three -- 25.0 is never
    // affordable. 2 + 3 + 3 = 8 adoptions, and the 25.0 law is what proves
    // the Trigger is deciding rather than passing everything.
    Check(
        Whole(fieldOf(legislatureId, "adopted")) == 8,
        "adopted is " + std::to_string(
            Whole(fieldOf(legislatureId, "adopted")))
            + ", expected 8 -- the eligibility Trigger admitted the wrong set"
    );

    // --- 5. Cross-mechanism notification ---------------------------------
    //
    // Every adoption raised the Capability; the register answered each one
    // without naming a legislature. One delivery lags by its delay, so the
    // register has recorded every adoption except the last session's.
    const std::int64_t recorded = Whole(fieldOf(registerId, "recorded"));
    Check(
        recorded > 0,
        "the register recorded nothing -- the Capability chain is broken"
    );
    Check(
        recorded == 8 || recorded == 5,
        "the register recorded " + std::to_string(recorded)
            + ", expected 8 (or 5 with the last session still in flight)"
    );
    // The value came from the law table, so this checks the payload survived
    // the Capability path rather than that something arrived.
    const kernel::MechanismValue lastShift =
        fieldOf(registerId, "last_shift");
    Check(
        NearTo(lastShift, 1.5)
            || NearTo(lastShift, -2.0)
            || NearTo(lastShift, 3.0),
        "the register's last_shift is not one of the law table's declared"
        " shifts -- the payload did not survive the Capability path"
    );

    if (failures != 0)
    {
        std::cerr << "politics reference: " << failures
                  << " check(s) failed\n";
        return 7;
    }
    std::cout << "politics reference: passed (4 laws, 3 offices, "
              << Whole(fieldOf(legislatureId, "adopted"))
              << " adoptions, " << recorded << " recorded)\n";
    return 0;
}
