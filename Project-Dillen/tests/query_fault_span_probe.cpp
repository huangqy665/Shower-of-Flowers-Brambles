// A Query Binding that fails at runtime names the line it was written on.
//
// A binding fails in a frame: no document is open, no parser is in the
// process, and the only thing at hand is a compiled slot id. Before this, the
// most a failure could say was which field faulted. Which line of which
// Package declared that binding was information the system had at compile time
// and dropped on the way to the runtime -- the same shape of loss as generated
// source arriving at the Authoring Pipeline as anonymous bytes.
//
// Two halves are checked, and both are needed:
//
//   * the PRODUCER side: the compiled view carries, for each bound field, the
//     span of the line that bound it. Checked against the real .dasset by
//     reading the file and finding the line -- not against a number this
//     probe made up.
//   * the CARRIER side: a binding compiled from that declaration keeps the
//     span, and an evaluation that fails reports it.
//
// Checking only the second would pass with every span pointing at byte zero,
// which is the failure this kind of plumbing invites: all the links present,
// every assertion green, and no line number anywhere.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "control_tree.hpp"
#include "frozen_presentation_catalog.hpp"
#include "presentation_compiler.hpp"
#include "presentation_schema.hpp"
#include "algorithm_execution_budget.hpp"
#include "query_binding.hpp"
#include "query_evaluator.hpp"
#include "standalone_session.hpp"

namespace
{
namespace fs = std::filesystem;
using namespace dillen;

const fs::path kGameRoot = "Dillen-Game";
const fs::path kMapContractsRoot = kGameRoot / "map/contracts";
const fs::path kMapMechanismRoot = kGameRoot / "production/map_world";
const fs::path kMapWorldRoot = kGameRoot / "map/world";
const fs::path kMapPresentationRoot = kGameRoot / "presentation/map_world";
const fs::path kPanelAsset =
    kMapPresentationRoot / "assets/province_panel.dasset";

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "query fault span: " << what << '\n';
        ++failures;
    }
}

// The 1-based line of the CONTROL that binds `name`.
//
// Read off the real file, so the expected number is the Package's rather than
// one pinned here. The `value = {` is load-bearing: `field = level` appears
// twice in this asset -- once in `requires`, declaring that the view may read
// it, and once in `content`, on the control that actually does. They are
// different statements and a fault belongs to the second. The first version
// of this helper matched on `field` alone, took the `requires` line, and
// reported the CODE as wrong when it was pointing exactly where it should.
std::uint32_t LineBinding(const fs::path& path, const std::string& name)
{
    std::ifstream stream(path);
    std::string line;
    std::uint32_t at = 0;
    while (std::getline(stream, line))
    {
        ++at;
        if (line.find("value = {") != std::string::npos
            && line.find("field = " + name) != std::string::npos)
        {
            return at;
        }
    }
    return 0;
}

}

int main()
{
    if (!fs::is_regular_file(kPanelAsset))
    {
        std::cerr << "query fault span: cannot find " << kPanelAsset.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    host::StandaloneSessionConfig config;
    config.sources.push_back({
        "world_map_contracts", kMapContractsRoot, 0, {}, {}, {}});
    config.sources.push_back({
        "world_map_mechanisms", kMapMechanismRoot, 50, {}, {}, {}});
    config.sources.push_back({
        "world_map_content", kMapWorldRoot, 100, {}, {}, {}});
    config.sources.push_back({
        "world_map_presentation", kMapPresentationRoot, 200, {}, {}, {}});
    config.rulesets.root = {
        kernel::StableRulesetId("dillen.map.world_root"),
        "dillen.map.world_root",
        1};
    config.rulesets.requireExplicitPackageRoles = true;

    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << "  " << diagnostic << '\n';
        }
        std::cerr << "query fault span: the world did not load\n";
        return 2;
    }

    // --- the producer side --------------------------------------------------
    const presentation_contract::PresentationAsset* binding = nullptr;
    for (const presentation_contract::PresentationAsset& asset : session.PresentationAssets())
    {
        if (asset.kind == "ui_binding")
        {
            binding = &asset;
            break;
        }
    }
    if (binding == nullptr)
    {
        std::cerr << "query fault span: the Package declares no ui_binding\n";
        return 3;
    }

    presentation::PresentationSchemaRegistry schema;
    presentation::RegisterBuiltinControls(schema);
    presentation::PresentationCompiler compiler;
    presentation::FrozenPresentationCatalog catalog;
    std::string message;
    if (compiler.Compile(
            schema,
            session.PresentationAssets(),
            session.Catalog(),
            catalog,
            message)
        != presentation::PresentationCompileStatus::Ok)
    {
        std::cerr << "query fault span: the view did not compile: "
                  << message << '\n';
        return 4;
    }
    presentation::ControlTree tree;
    if (tree.Bind(
            catalog,
            presentation::StablePresentationViewId(binding->canonicalName),
            session.Catalog(),
            message)
        != presentation::ControlTreeStatus::Ok)
    {
        std::cerr << "query fault span: the tree did not bind: " << message
                  << '\n';
        return 4;
    }
    const presentation::CompiledPresentationView& view = tree.View();

    Check(!view.bindings.empty(),
        "the view binds no fields, so there is nothing to locate");

    for (const presentation::CompiledViewBinding& bound : view.bindings)
    {
        const source::SourceSpan& span = bound.declaration;
        const std::string& name = bound.field;
        // The span the READER will actually report. It used to sit in a
        // vector parallel to the names and be copied into a binding the
        // reader rebuilt from scratch; it now rides on the compiled binding
        // itself, so there is one span rather than two that have to agree.
        Check(bound.query.declaration.begin.line == span.begin.line
                && bound.query.declaration.begin.source
                    == span.begin.source,
            "the compiled binding for '" + name
                + "' and the view disagree about where it was written");
        Check(span.begin.source != source::kInvalidSourceId,
            "the binding for '" + name + "' carries no source at all");
        // The line the Package actually wrote it on. Read off the file rather
        // than pinned here, so the assertion stays true when somebody edits
        // the asset and false when the plumbing breaks.
        const std::uint32_t expected = LineBinding(kPanelAsset, name);
        Check(expected != 0,
            "could not find the line binding '" + name + "' in "
                + kPanelAsset.filename().string());
        Check(span.begin.line == expected,
            "the binding for '" + name + "' says line "
                + std::to_string(span.begin.line) + ", but "
                + kPanelAsset.filename().string() + " declares it on line "
                + std::to_string(expected));
        Check(span.begin.column > 0,
            "the binding for '" + name + "' has no column");
    }

    // --- the carrier side ---------------------------------------------------
    //
    // A binding compiled from that declaration, then failed on purpose. The
    // subject kind is deliberately wrong, which is the cheapest way to reach
    // a Fault without breaking the world.
    {
        kernel::QueryBindingDefinition definition;
        definition.subject = kernel::QuerySubjectKind::MechanismInstance;
        definition.mechanismDefinition = view.definition;
        definition.field = view.bindings.front().field;
        definition.declaration = view.bindings.front().declaration;

        kernel::CompiledQueryBinding compiled;
        std::string why;
        Check(kernel::CompileQueryBinding(
                definition, session.Catalog(), compiled, why),
            "the binding did not compile: " + why);
        Check(compiled.declaration.begin.line
                == definition.declaration.begin.line
            && compiled.declaration.begin.source
                == definition.declaration.begin.source,
            "compilation dropped the declaration span -- a compiled binding "
            "is what the runtime holds, so losing it here loses it for good");

        kernel::AlgorithmExecutionPolicy policy;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::QuerySubject subject;
        // An Entity subject for a MechanismInstance binding: the mismatch the
        // evaluator refuses.
        subject.kind = kernel::QuerySubjectKind::Entity;
        subject.id = 1;
        const runtime::QueryEvaluationResult faulted =
            runtime::EvaluateQueryBinding(
                compiled,
                session.Runtime().Query(),
                session.Catalog(),
                subject,
                budget);
        Check(faulted.status == runtime::QueryEvaluationStatus::Fault,
            "the mismatched subject did not fault");
        Check(!faulted.message.empty(), "the fault carries no message");
        // The whole point.
        Check(faulted.span.begin.source
                == definition.declaration.begin.source
            && faulted.span.begin.line == definition.declaration.begin.line,
            "the fault reports line "
                + std::to_string(faulted.span.begin.line)
                + ", expected the binding's own line "
                + std::to_string(definition.declaration.begin.line));

        // A success does not need to carry one, but must not carry a wrong
        // one: an Ok result with a stale span would be read as "this is where
        // the value came from", which is not what it means.
        runtime::QuerySubject absent;
        absent.kind = kernel::QuerySubjectKind::MechanismInstance;
        absent.id = 0;
        const runtime::QueryEvaluationResult missing =
            runtime::EvaluateQueryBinding(
                compiled,
                session.Runtime().Query(),
                session.Catalog(),
                absent,
                budget);
        Check(missing.status == runtime::QueryEvaluationStatus::Missing,
            "the default skip policy did not preserve an absent subject");
        Check(missing.span.begin.line == definition.declaration.begin.line,
            "Missing dropped the declaration span -- every outcome that is "
            "not Ok has to say where the binding was written, or the caller "
            "has to special-case which ones do");

        definition.missing = kernel::QueryMissingPolicy::Fault;
        kernel::CompiledQueryBinding strict;
        Check(kernel::CompileQueryBinding(
                definition, session.Catalog(), strict, why),
            "the strict missing-policy binding did not compile: " + why);
        const runtime::QueryEvaluationResult strictMissing =
            runtime::EvaluateQueryBinding(
                strict,
                session.Runtime().Query(),
                session.Catalog(),
                absent,
                budget);
        Check(strictMissing.status == runtime::QueryEvaluationStatus::Fault,
            "missing = fault was ignored on a scope-less Query");

        definition.missing = kernel::QueryMissingPolicy::Empty;
        kernel::CompiledQueryBinding optional;
        Check(kernel::CompileQueryBinding(
                definition, session.Catalog(), optional, why),
            "the empty missing-policy binding did not compile: " + why);
        const runtime::QueryEvaluationResult optionalMissing =
            runtime::EvaluateQueryBinding(
                optional,
                session.Runtime().Query(),
                session.Catalog(),
                absent,
                budget);
        Check(optionalMissing.status == runtime::QueryEvaluationStatus::Empty,
            "missing = empty was ignored on a scope-less Query");
    }

    if (failures != 0)
    {
        std::cerr << "query fault span: " << failures << " failure(s)\n";
        return 5;
    }
    std::cout << "query fault span: passed (" << view.bindings.size()
              << " bindings located in " << kPanelAsset.filename().string()
              << ", and a runtime fault reports the line)\n";
    return 0;
}
