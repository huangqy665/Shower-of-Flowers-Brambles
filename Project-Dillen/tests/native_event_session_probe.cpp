#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "runtime_persistence.hpp"
#include "cli_inspector.hpp"
#include "semantic_algorithm_executor.hpp"
#include "standalone_session.hpp"

namespace {

using namespace dillen;

std::shared_ptr<parser::NativeSourceDocument> Variant(
    const parser::NativeSourceDocument& original,
    const std::string& body,
    parser::DiagnosticBag& diagnostics
)
{
    parser::NativeSourceBinding binding;
    binding.name = "sample.event.negative";
    binding.pattern = "events/test.txt";
    binding.contentType = "game.event_text";
    binding.interactions = {original.interactions.front().layout};
    binding.operators = original.operators;
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!parser::RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics)) return {};
    parser::SourceBuffer source(991, "events/test.txt", "events/test.txt", body);
    parser::ParseArtifact artifact;
    if (!parsers.All().front().parseSource(source, diagnostics, artifact)) return {};
    const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
    return document ? *document : nullptr;
}

bool CheckGlobalFlags(host::StandaloneSession& session, runtime::SemanticEffectArguments arguments,
    const kernel::AlgorithmExecutionPolicy& policy)
{
    const parser::NativeSourceDocument* original = nullptr;
    for (const auto& source : session.NativeSources())
        if (source->bindingName == "game.events.global_flags") original = source.get();
    if (!original) return false;
    const auto worldType = kernel::StableEntityTypeId("dillen.world.state");
    const auto worldEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(worldType, "sample.event.world"));
    const auto component = kernel::StableComponentTypeId("dillen.script.flags");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "flags");
    if (!slot) return false;
    const auto read = [&]() -> kernel::MechanismValue {
        const auto* record = session.World().Components().Find(worldEntity, component);
        return record ? record->values[slot->value] : kernel::MechanismValue{};
    };
    const auto program = kernel::StableContextProgramId("dillen.events::20990001");
    const auto entry = kernel::StableContextEntryId(program, "acknowledge");
    const auto initial = read();
    const auto revision = session.World().Revision();
    if (session.Runtime().ApplyContextProgram(program, entry, arguments, 0, policy)
        || read() != initial || session.World().Revision() != revision) return false;
    arguments.roles = {std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
        worldType.value, worldEntity.value}}};
    auto wrongRole = arguments;
    wrongRole.roles.front()->front().type = arguments.subject->type;
    wrongRole.roles.front()->front().value = arguments.subject->id;
    if (session.Runtime().ApplyContextProgram(program, entry, wrongRole, 0, policy)
        || read() != initial || session.World().Revision() != revision) return false;
    if (!session.Runtime().ApplyContextProgram(program, entry, arguments, 0, policy)) return false;
    using Value = kernel::MechanismValue;
    const Value expected(Value::Object{{"retained", Value(true)}, {"new_core_native_event_probe_result", Value(true)}});
    if (read() != expected || !session.Runtime().ApplyContextProgram(program, entry, arguments, 0, policy)
        || read() != expected) return false;
    const auto compile = [&](const std::string& trigger, const std::string& effects,
                             kernel::AlgorithmSemanticContextTransaction& transaction) {
        parser::DiagnosticBag diagnostics;
        const auto source = Variant(*original, "country_event = { id = 20990001 is_triggered_only = yes "
            + trigger + " option = { option_id = acknowledge name = DISPLAY " + effects + " } }", diagnostics);
        std::vector<authoring::BoundNativeInteraction> bound;
        const bool success = source && authoring::BindNativeSourceDocument(*source, bound, diagnostics)
            && bound.size() == 1 && authoring::ResolveNativeInteractionTransaction(bound.front(), "acknowledge",
                session.Catalog(), transaction, diagnostics);
        if (!success) for (const auto& diagnostic : diagnostics.All())
            std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
        return success;
    };
    kernel::AlgorithmSemanticContextTransaction transaction;
    if (!compile("trigger = { has_global_flag = retained }",
            "set_global_flag = Alpha set_global_flag = alpha clr_global_flag = absent", transaction)
        || !session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy)) return false;
    const Value caseSensitive(Value::Object{{"retained", Value(true)}, {"new_core_native_event_probe_result", Value(true)},
        {"Alpha", Value(true)}, {"alpha", Value(true)}});
    if (read() != caseSensitive) return false;
    if (!compile("trigger = { not = { has_global_flag = missing } has_global_flag = Alpha }",
            "clr_global_flag = Alpha clr_global_flag = Alpha", transaction)
        || !session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy)) return false;
    if (!compile("", "set_global_flag = staged WORLD = { limit = { has_global_flag = staged } "
            "set_global_flag = saw_staged } clr_global_flag = staged", transaction)
        || !session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy)) return false;
    const auto staged = read();
    const auto& stagedMembers = std::get<Value::Object>(staged.data);
    if (stagedMembers.count("staged") || !stagedMembers.count("saw_staged") || !stagedMembers.count("alpha")) return false;
    const auto afterErase = read();
    if (!compile("trigger = { has_global_flag = Alpha }", "set_global_flag = bad", transaction)
        || session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::PreconditionRejected
        || read() != afterErase) return false;
    auto missingRole = arguments;
    missingRole.roles.clear();
    if (session.Runtime().ApplySemanticTransaction(transaction, missingRole, 0, policy).precondition.outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Fault || read() != afterErase) return false;
    if (compile("", "set_global_flag = \"\"", transaction) || transaction.resolved) return false;
    if (!compile("", "set_global_flag = first set_global_flag = second", transaction)) return false;
    auto limited = policy;
    limited.instructionBudget = 1;
    const auto beforeBudget = session.World().Revision();
    if (session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, limited)
        || read() != afterErase || session.World().Revision() != beforeBudget) return false;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> bytes;
    if (!persistence.Save(session.Runtime(), bytes)
        || !compile("", "clr_global_flag = retained", transaction)
        || !session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy)
        || !persistence.Load(session.Runtime(), bytes) || read() != afterErase) return false;
    return true;
}

bool CheckDecisions(host::StandaloneSession& session, runtime::SemanticEffectArguments arguments,
    const kernel::AlgorithmExecutionPolicy& policy)
{
    using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
    using Value = kernel::MechanismValue;
    const parser::NativeSourceDocument* original = nullptr;
    for (const auto& source : session.NativeSources())
        if (source->bindingName == "game.decisions.global_flags") original = source.get();
    if (!original || original->interactions.size() != 3 || original->operators.empty()) return false;
    const auto* imported = session.AuthoringSourceMap().FindDocument(original->operators.front().declarationSpan.begin.source);
    if (!imported || imported->canonicalPath.find("decisions/") != std::string::npos
        || imported->canonicalPath.find("global_flags.dsource") == std::string::npos) return false;
    const auto worldType = kernel::StableEntityTypeId("dillen.world.state");
    const auto worldEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(worldType, "sample.event.world"));
    const auto flags = kernel::StableComponentTypeId("dillen.script.flags");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(flags, 1, "flags");
    if (!slot) return false;
    const auto read = [&]() { return session.World().Components().Find(worldEntity, flags)->values[slot->value]; };
    auto baseline = std::get<Value::Object>(read().data);
    const auto write = [&](const Value::Object& members) {
        kernel::WorldTransaction transaction;
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField(worldEntity, flags, *slot, Value(members)));
        return session.Runtime().ApplyImmediate(transaction, 0);
    };
    arguments.roles = {std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
        worldType.value, worldEntity.value}}};
    const std::string name = "dillen.decisions::new_core_native_decision_direct_probe";
    const auto program = kernel::StableContextProgramId(name);
    const auto potential = kernel::StableContextPredicateId(program, "potential");
    const auto allow = kernel::StableContextPredicateId(program, "allow");
    const auto* compiled = session.Catalog().FindContextProgram(program);
    if (!compiled || compiled->predicates.size() != 2 || compiled->entries.size() != 1
        || compiled->precondition.predicate.kind != kernel::AlgorithmSemanticPredicateKind::And
        || compiled->precondition.predicate.children.size() != 2) return false;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> initial;
    if (!persistence.Save(session.Runtime(), initial)
        || session.Runtime().QueryContextPredicate(program, potential, arguments, policy).outcome != Outcome::NoMatch
        || session.Runtime().QueryContextPredicate(program, allow, arguments, policy).outcome != Outcome::Match
        || session.Runtime().ApplyContextProgram(program, std::nullopt, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::PreconditionRejected) return false;
    auto enabled = baseline;
    enabled["new_core_native_decision_direct_enable"] = Value(true);
    if (!write(enabled) || session.Runtime().CheckContextProgram(program, arguments, policy).outcome != Outcome::Match
        || !write(baseline)) return false;
    const auto revision = session.World().Revision();
    if (session.Runtime().ApplyContextProgram(program, std::nullopt, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::PreconditionRejected
        || session.World().Revision() != revision || read() != Value(baseline)) return false;
    if (!write(enabled)) return false;
    auto missing = arguments;
    missing.roles.clear();
    if (session.Runtime().ApplyContextProgram(program, std::nullopt, missing, 0, policy)
        || read() != Value(enabled)) return false;
    host::CliInspector inspector(session.Runtime(), session.Catalog());
    std::ostringstream output, errors;
    const auto subjectText = std::to_string(arguments.subject->id);
    const auto rolesText = " world=" + std::to_string(worldEntity.value);
    if (!inspector.ExecuteLine("context predicate " + name + " " + subjectText + " allow" + rolesText, output, errors).success
        || !inspector.ExecuteLine("context invoke " + name + " " + subjectText + " -" + rolesText, output, errors).success) return false;
    auto expected = enabled;
    expected["new_core_native_decision_direct_result"] = Value(true);
    if (read() != Value(expected)) return false;
    const auto compile = [&](const std::string& body, kernel::AlgorithmSemanticContextTransaction& transaction) {
        transaction = {};
        parser::DiagnosticBag diagnostics;
        const auto source = Variant(*original, "diplomatic_decisions = { sample = { " + body + " } }", diagnostics);
        std::vector<authoring::BoundNativeInteraction> bound;
        return source && authoring::BindNativeSourceDocument(*source, bound, diagnostics) && bound.size() == 1
            && authoring::ResolveNativeInteractionTransaction(bound.front(), std::nullopt, session.Catalog(), transaction, diagnostics);
    };
    kernel::AlgorithmSemanticContextTransaction transaction;
    if (!compile("potential = { has_global_flag = new_core_native_decision_direct_enable } "
            "allow = { has_global_flag = allow_enable } effect = { set_global_flag = completed }", transaction)
        || session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::PreconditionRejected || read() != Value(expected)) return false;
    expected["allow_enable"] = Value(true);
    if (!write(expected) || !session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy)) return false;
    expected["completed"] = Value(true);
    if (read() != Value(expected)) return false;
    for (const auto& invalid : {
            "potential = {} effect = {}", "allow = {} effect = {}",
            "potential = {} potential = {} allow = {} effect = {}",
            "potential = {} allow = { unknown = yes } effect = {}",
            "potential = {} allow = {} effect = { unknown = yes }",
            "potential = {} allow = { and = {} } effect = {}"})
        if (compile(invalid, transaction) || transaction.resolved) return false;
    std::vector<std::uint8_t> saved, restored;
    return persistence.Save(session.Runtime(), saved) && write(baseline)
        && persistence.Load(session.Runtime(), saved) && read() == Value(expected)
        && persistence.Save(session.Runtime(), restored) && saved == restored
        && persistence.Load(session.Runtime(), initial);
}

bool CheckNativeConditions(host::StandaloneSession& session, const runtime::SemanticScopeSubject& subject)
{
    std::ifstream input("Dillen-Game/events/source_layout.dsource", std::ios::binary);
    if (!input) return false;
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    parser::DiagnosticBag diagnostics;
    parser::ParseArtifact layoutArtifact;
    if (!parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)) return false;
    const auto* frontend = layoutParsers.Find(parser::kSourceLayoutParser);
    const parser::SourceBuffer layoutSource(992, "events/source_layout.dsource",
        "Dillen-Game/events/source_layout.dsource", text);
    if (!frontend || !frontend->parseSource(layoutSource, diagnostics, layoutArtifact)) return false;
    const auto* bindings = layoutArtifact.As<std::vector<parser::NativeSourceBinding>>();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!bindings || !parser::RegisterNativeSourceBindings(*bindings, templates, parsers, diagnostics)) return false;
    const auto revision = session.World().Revision();
    const auto countryType = kernel::StableEntityTypeId("dillen.country");
    const auto regionType = kernel::StableEntityTypeId("dillen.map.region");
    const auto sourceEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(countryType, "sample.event.source"));
    const auto recipientEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(countryType, "sample.event.recipient"));
    const auto regionEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(regionType, "sample.event.region"));
    using Roles = std::vector<std::optional<std::vector<kernel::MechanismReference>>>;
    const Roles roles = {
        std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, countryType.value, sourceEntity.value}},
        std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, countryType.value, recipientEntity.value}}
    };
    const auto parse = [&](const std::string& body, parser::DiagnosticBag& issues) {
        parser::ParseArtifact artifact;
        const parser::SourceBuffer source(993, "events/condition_test.txt", "events/condition_test.txt", body);
        if (!parsers.All().front().parseSource(source, issues, artifact))
            return std::shared_ptr<parser::NativeSourceDocument>{};
        const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        return document ? *document : nullptr;
    };
    const auto compile = [&](const std::string& keyword, const std::string& clause,
                            kernel::AlgorithmSemanticQueryPredicate& predicate) {
        parser::DiagnosticBag issues;
        const auto document = parse(keyword + " = { id = 1 trigger = { " + clause + " } }", issues);
        std::vector<authoring::BoundNativeInteraction> bound;
        const bool success = document && authoring::BindNativeSourceDocument(*document, bound, issues)
            && authoring::ResolveNativeInteractionPredicates(bound, session.Catalog(), issues);
        if (!success) for (const auto& issue : issues.All()) std::cerr << parser::FormatDiagnostic(issue) << '\n';
        if (success) predicate = *bound.front().fields[1].resolvedPredicate;
        return success;
    };
    const auto evaluate = [&](const kernel::AlgorithmSemanticQueryPredicate& predicate,
                              std::optional<runtime::SemanticScopeSubject> actor, const Roles& contextRoles) {
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 512;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{
            session.Runtime().Query(), session.Runtime().Snapshot(), session.Catalog(), budget};
        context.subject = actor;
        context.roles = contextRoles;
        return runtime::EvaluateSemanticPredicate(predicate, context);
    };
    using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
    for (const auto& clause : std::vector<std::pair<std::string, Outcome>>{
            {"tag = JAP", kernel::AlgorithmSemanticPredicateOutcome::Match},
            {"tag = CHI", kernel::AlgorithmSemanticPredicateOutcome::NoMatch},
            {"tag = JAP not = { tag = CHI }", kernel::AlgorithmSemanticPredicateOutcome::Match},
            {"or = { tag = CHI TAG = JAP }", kernel::AlgorithmSemanticPredicateOutcome::Match},
            {"owns = 630", Outcome::NoMatch}, {"controls = 630", Outcome::Match},
            {"is_core = 630", Outcome::NoMatch},
            {"FROM = { owns = 630 not = { controls = 630 } not = { is_core = 630 } }", Outcome::Match},
            {"THIS = { is_core = 630 not = { owns = 630 } not = { controls = 630 } }", Outcome::Match},
            {"faction = axis", Outcome::Match}, {"faction = allies", Outcome::NoMatch},
            {"FROM = { faction = axis }", Outcome::NoMatch},
            {"government = constitutional_monarchy", Outcome::Match},
            {"government = unknown_government", Outcome::NoMatch},
            {"FROM = { government = constitutional_monarchy }", Outcome::Missing},
            {"ai = no", Outcome::Match}, {"ai = yes", Outcome::NoMatch},
            {"FROM = { ai = yes }", Outcome::Match}, {"THIS = { ai = no }", Outcome::Missing},
            {"tag = JAP FROM = { tag = CHI THIS = { tag = CHC } tag = CHI } "
                "THIS = { tag = CHC FROM = { tag = CHI } tag = CHC } tag = JAP", Outcome::Match},
            {"THIS = { tag = JAP }", Outcome::NoMatch}})
    {
        kernel::AlgorithmSemanticQueryPredicate predicate;
        if (!compile("country_event", clause.first, predicate)) return false;
        const auto result = evaluate(predicate, subject, roles);
        if (result.outcome != clause.second || result.sourceSpan.begin.source != 993)
        {
            std::cerr << "Native condition returned the wrong outcome: " << clause.first << " " << result.message << '\n';
            return false;
        }
        if (evaluate(predicate, std::nullopt, roles).outcome != Outcome::Missing) return false;
    }
    const runtime::SemanticScopeSubject province{
        kernel::AlgorithmSemanticScopeSubjectKind::Entity, regionType.value, regionEntity.value, {}};
    for (const auto& clause : std::vector<std::pair<std::string, Outcome>>{
            {"province_id = 630 controlled_by = JAP owned_by = CHI", Outcome::Match},
            {"controller = { tag = JAP }", Outcome::Match},
            {"controller = { tag = CHI }", Outcome::NoMatch},
            {"controller = { tag = JAP FROM = { tag = CHI } THIS = { tag = CHC } tag = JAP }", Outcome::Match},
            {"controller = { THIS = { tag = JAP } }", Outcome::NoMatch}})
    {
        kernel::AlgorithmSemanticQueryPredicate predicate;
        if (!compile("province_event", clause.first, predicate)
            || evaluate(predicate, province, roles).outcome != clause.second) return false;
    }
    for (const auto* clause : {"FROM = { tag = JAP }", "not = { FROM = { tag = JAP } }",
            "THIS = { tag = JAP }"})
    {
        kernel::AlgorithmSemanticQueryPredicate predicate;
        if (!compile("country_event", clause, predicate)
            || evaluate(predicate, subject, {}).outcome != Outcome::Missing) return false;
        auto invalidRoles = roles;
        invalidRoles.front()->push_back(invalidRoles.front()->front());
        if (std::string(clause).find("FROM") != std::string::npos
            && evaluate(predicate, subject, invalidRoles).outcome != Outcome::Fault) return false;
    }
    kernel::AlgorithmSemanticQueryPredicate predicate;
    if (!compile("country_event", "FROM = { tag = CHI }", predicate)) return false;
    auto wrongType = roles;
    wrongType.front()->front().type = regionType.value;
    wrongType.front()->front().value = regionEntity.value;
    if (evaluate(predicate, subject, wrongType).outcome != Outcome::Fault) return false;
    for (const auto* clause : {"ROOT = { tag = JAP }", "FROM = JAP", "ai = unknown", "controls = invalid"})
    {
        parser::DiagnosticBag issues;
        const auto document = parse(std::string("country_event = { id = 1 trigger = { ") + clause + " } }", issues);
        std::vector<authoring::BoundNativeInteraction> rejected;
        if (!document || authoring::BindNativeSourceDocument(*document, rejected, issues)
            || !rejected.empty() || !issues.HasErrors()) return false;
    }
    parser::DiagnosticBag mismatch;
    const auto document = parse("country_event = { id = 1 trigger = { controller = { tag = JAP } } }", mismatch);
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, mismatch)
        || authoring::ResolveNativeInteractionPredicates(bound, session.Catalog(), mismatch)
        || bound.front().fields[1].resolvedPredicate || mismatch.All().empty()
        || mismatch.All().front().span.begin.source != 993) return false;
    if (session.World().Revision() != revision) return false;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> saved;
    if (!persistence.Save(session.Runtime(), saved)) return false;
    const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
    const auto membership = kernel::StableRelationTypeId("dillen.country.in_faction");
    const auto factionType = kernel::StableEntityTypeId("dillen.faction");
    const auto factionEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(factionType, "sample.event.faction"));
    kernel::WorldTransaction remove;
    remove.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control,
        kernel::EntityId{subject.id}, regionEntity)));
    remove.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(membership,
        kernel::EntityId{subject.id}, factionEntity)));
    if (!session.Runtime().ApplyImmediate(remove, 0)
        || !compile("province_event", "controller = { tag = JAP }", predicate)
        || evaluate(predicate, province, roles).outcome != Outcome::NoMatch
        || !compile("province_event", "owned_by = CHI", predicate)
        || evaluate(predicate, province, roles).outcome != Outcome::Match
        || !compile("country_event", "faction = axis", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !persistence.Load(session.Runtime(), saved)) return false;
    if (evaluate(predicate, subject, roles).outcome != Outcome::Match) return false;
    parser::DiagnosticBag effectIssues;
    const auto effects = parse(R"(country_event = {
        id = scope_effects
        trigger = { tag = JAP }
        immediate = { dissent = 1 FROM = { dissent = 2 THIS = { dissent = 3 } dissent = 4 } dissent = 5 }
        option = { option_id = apply name = DISPLAY THIS = { dissent = 6 } dissent = 7 }
    })", effectIssues);
    if (!effects) return false;
    effects->interactions.front().layout.commitPredicateFields = {"trigger"};
    std::vector<authoring::BoundNativeInteraction> effectBound;
    kernel::AlgorithmSemanticContextTransaction transaction;
    if (!authoring::BindNativeSourceDocument(*effects, effectBound, effectIssues)
        || !authoring::ResolveNativeInteractionTransaction(effectBound.front(), "apply",
            session.Catalog(), transaction, effectIssues)) return false;
    runtime::SemanticEffectArguments arguments;
    arguments.subject = subject;
    arguments.roles = roles;
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 1024;
    auto missingSource = arguments;
    missingSource.roles.front().reset();
    const auto before = session.World().Revision();
    if (session.Runtime().ApplySemanticTransaction(transaction, missingSource, 0, policy)
        || session.World().Revision() != before) return false;
    if (!session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy)) return false;
    const auto sentiment = kernel::StableComponentTypeId("dillen.country.sentiment");
    const auto dissent = session.Catalog().ResolveComponentFieldSlot(sentiment, 1, "dissent");
    if (!dissent) return false;
    const auto read = [&](kernel::EntityId actor) -> kernel::MechanismValue {
        const auto* record = session.World().Components().Find(actor, sentiment);
        return record ? record->values[dissent->value] : kernel::MechanismValue{};
    };
    return read(kernel::EntityId{subject.id}) == kernel::MechanismValue(23.0)
        && read(sourceEntity) == kernel::MechanismValue(26.0)
        && read(recipientEntity) == kernel::MechanismValue(39.0)
        && persistence.Load(session.Runtime(), saved);
}

}

int main()
{
    host::StandaloneSessionConfig config;
    config.sources = {
        {"country_contracts", "Dillen-Game/country/contracts", 0, {}, "", {}},
        {"events", "Dillen-Game/events", 0, {}, "",
            {"PrideOfTheFleet.txt", "pride_of_the_fleet.dsource", "packages/fleet_events.dpackage"}},
        {"script_contracts", "Dillen-Game/common/contracts", 0, {}, "", {}},
        {"global_flags", "Dillen-Game/events", 0, {}, "",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_events.dpackage"}},
        {"fixture", "Project-Dillen/tests/fixtures/native_event_session", 0, {}, "", {}},
        {"map_contracts", "Dillen-Game/map/contracts", 0, {}, "", {}},
        {"diplomacy_contracts", "Dillen-Game/diplomacy/contracts", 0, {}, "", {}},
        {"decisions", "Dillen-Game/decisions", 0, {}, "decisions",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_decisions.dpackage"}}
    };
    config.requireNativeSemanticBinding = true;
    config.rulesets.root = {kernel::StableRulesetId("sample.event.root"), "sample.event.root", 1};
    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        std::cerr << report.message << '\n';
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return 1;
    }
    const auto type = kernel::StableEntityTypeId("dillen.country");
    const auto entity = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.event.subject"));
    const auto component = kernel::StableComponentTypeId("dillen.country.sentiment");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "dissent");
    const auto read = [&]() -> kernel::MechanismValue {
        const auto* record = session.World().Components().Find(entity, component);
        return record && slot ? record->values[slot->value] : kernel::MechanismValue{};
    };
    const auto lower = kernel::StableContextProgramId("dillen.events::400");
    const auto higher = kernel::StableContextProgramId("dillen.events::401");
    const auto lowerChoice = kernel::StableContextEntryId(lower, "acknowledge");
    const auto higherChoice = kernel::StableContextEntryId(higher, "acknowledge");
    if (!slot || session.Catalog().ContextProgramCount() != 6
        || session.BoundNativeInteractions().size() != 6
        || read() != kernel::MechanismValue(10.0)) return 2;
    const parser::NativeSourceDocument* original = nullptr;
    for (const auto& document : session.NativeSources())
        if (document->bindingName == "game.events.fleet") original = document.get();
    if (!original) return 3;
    for (const auto program : {lower, higher})
    {
        const auto* compiled = session.Catalog().FindContextProgram(program);
        if (!compiled || compiled->entries.size() != 1) return 3;
        const auto& predicate = compiled->entries.front().transaction.precondition.predicate;
        const auto* source = session.AuthoringSourceMap().FindDocument(
            predicate.sourceSpan.begin.source);
        if (!source || source->canonicalPath.find("prideofthefleet.txt") == std::string::npos) return 3;
    }
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{
        kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, entity.value, {}};
    if (!CheckNativeConditions(session, *arguments.subject))
    {
        std::cerr << "Native condition failed shared layout/Schema/world evaluation\n";
        return 17;
    }
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 512;
    const auto invoke = [&](kernel::ContextProgramId program, kernel::ContextEntryId choice) {
        return session.Runtime().ApplyContextProgram(program, choice, arguments, 0, policy);
    };
    persistence::RuntimePersistenceService queryPersistence;
    std::vector<std::uint8_t> beforeQuery;
    std::vector<std::uint8_t> afterQuery;
    if (!queryPersistence.Save(session.Runtime(), beforeQuery)
        || session.Runtime().CheckContextProgram(lower, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Match
        || session.Runtime().CheckContextProgram(higher, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Match
        || session.Runtime().QueryContextPredicate(lower,
            kernel::StableContextPredicateId(lower, "trigger"), arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Fault
        || !queryPersistence.Save(session.Runtime(), afterQuery) || beforeQuery != afterQuery) return 16;
    const auto revision = session.World().Revision();
    if (session.Runtime().ApplyContextProgram(lower, std::nullopt, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::EntryMissing
        || invoke(lower, higherChoice).status != runtime::SemanticTransactionStatus::EntryMissing
        || session.World().Revision() != revision) return 4;
    auto missingSubject = arguments;
    missingSubject.subject.reset();
    auto unknownSubject = arguments;
    unknownSubject.subject->id = kernel::StableEntityId(
        kernel::StableEntityDefinitionId(type, "sample.event.absent")).value;
    if (session.Runtime().ApplyContextProgram(lower, lowerChoice, missingSubject, 0, policy)
        || session.Runtime().ApplyContextProgram(lower, lowerChoice, unknownSubject, 0, policy)
        || session.World().Revision() != revision || read() != kernel::MechanismValue(10.0)) return 12;
    if (!invoke(lower, lowerChoice) || read() != kernel::MechanismValue(8.0)
        || !invoke(lower, lowerChoice) || read() != kernel::MechanismValue(6.0)) return 5;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> saved;
    if (!persistence.Save(session.Runtime(), saved) || !invoke(higher, higherChoice)
        || read() != kernel::MechanismValue(8.0)
        || !persistence.Load(session.Runtime(), saved)
        || read() != kernel::MechanismValue(6.0)
        || !invoke(higher, higherChoice) || read() != kernel::MechanismValue(8.0)) return 6;
    for (std::size_t count = 0; count < 5; ++count)
        if (!invoke(lower, lowerChoice)) return 7;
    if (read() != kernel::MechanismValue(-2.0)) return 7;
    const std::string choice = "option = { option_id = acknowledge name = DISPLAY dissent = -2 }";
    for (const auto& invalid : std::vector<std::string>{
            "", "is_triggered_only = no", "is_triggered_only = { yes }",
            "is_triggered_only = yes is_triggered_only = yes",
            "is_triggered_only = yes trigger = { unknown = yes }"})
    {
        parser::DiagnosticBag diagnostics;
        const auto document = Variant(*original, "country_event = { id = 400 " + invalid + " " + choice + " }", diagnostics);
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!document || authoring::BindNativeSourceDocument(*document, bound, diagnostics)
            || !bound.empty() || !diagnostics.HasErrors()) return 8;
    }
    for (const auto& predicate : {std::string("{ dissent > 100 }"), std::string("{}")})
    {
        parser::DiagnosticBag diagnostics;
        const auto document = Variant(*original, "country_event = { id = 400 is_triggered_only = yes trigger = "
            + predicate + " " + choice + " }", diagnostics);
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!document || !authoring::BindNativeSourceDocument(*document, bound, diagnostics)
            || bound.front().unguardedInvocation || bound.front().commitPredicateIndices.empty()) return 9;
        kernel::AlgorithmSemanticContextTransaction transaction;
        const bool resolved = authoring::ResolveNativeInteractionTransaction(bound.front(), "acknowledge",
            session.Catalog(), transaction, diagnostics);
        if (predicate == "{}")
        {
            if (resolved || !diagnostics.HasErrors()) return 10;
        }
        else if (!resolved || session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::PreconditionRejected) return 11;
    }
    if (!CheckGlobalFlags(session, arguments, policy))
    {
        std::cerr << "Native global flag invocation/query/save contract failed\n";
        return 13;
    }
    if (!CheckDecisions(session, arguments, policy))
    {
        std::cerr << "Native decisions failed shared binding, two-condition revalidation or save/load\n";
        return 25;
    }
    const auto lifecycleType = kernel::StableComponentTypeId("dillen.country.lifecycle");
    const auto activeSlot = session.Catalog().ResolveComponentFieldSlot(lifecycleType, 1, "active");
    if (!activeSlot) return 21;
    const auto setActive = [&](bool value)
    {
        kernel::WorldTransaction transaction;
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField(
            kernel::EntityId{arguments.subject->id}, lifecycleType, *activeSlot, kernel::MechanismValue(value)));
        return session.Runtime().ApplyImmediate(transaction, 0);
    };
    parser::DiagnosticBag inactiveDiagnostics;
    const auto conditional = Variant(*original,
        "country_event = { id = 400 trigger = { not = { dissent > 100000 } } " + choice + " }", inactiveDiagnostics);
    std::vector<authoring::BoundNativeInteraction> guarded;
    kernel::AlgorithmSemanticContextTransaction guardedTransaction;
    if (!conditional || !authoring::BindNativeSourceDocument(*conditional, guarded, inactiveDiagnostics)
        || !authoring::ResolveNativeInteractionTransaction(guarded.front(), "acknowledge",
            session.Catalog(), guardedTransaction, inactiveDiagnostics) || !setActive(false)) return 22;
    const auto inactiveValue = read();
    const auto inactiveRevision = session.World().Revision();
    const auto refused = session.Runtime().ApplySemanticTransaction(guardedTransaction, arguments, 0, policy);
    if (refused.status != runtime::SemanticTransactionStatus::PreconditionRejected
        || refused.precondition.outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch
        || read() != inactiveValue || session.World().Revision() != inactiveRevision) return 23;
    if (session.Runtime().CheckContextProgram(lower, arguments, policy).outcome
        != kernel::AlgorithmSemanticPredicateOutcome::Match || !setActive(true)) return 24;
    auto excluded = config;
    excluded.sources[3].includePatterns = {"NewCoreNativeEffectProbe.txt", "packages/global_flag_events.dpackage"};
    host::StandaloneSession excludedSession;
    if (excludedSession.Start(excluded, report))
    {
        std::cerr << "An explicitly excluded source layout was imported anyway\n";
        return 14;
    }
    std::cout << "Native event/decision session probe: passed (events 400/401/20990001 and three declared decisions; fixture world save/load, not native historical-world acceptance)\n";
    return 0;
}
