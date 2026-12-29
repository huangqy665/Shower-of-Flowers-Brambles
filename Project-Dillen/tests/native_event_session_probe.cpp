#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "runtime_persistence.hpp"
#include "context_call.hpp"
#include "cli_inspector.hpp"
#include "semantic_algorithm_executor.hpp"
#include "standalone_session.hpp"
#include "authoring_parser.hpp"
#include "native_event_dependencies.hpp"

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
    binding.operators = original.Operators();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!parser::RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics)) return {};
    const auto source = std::make_shared<const parser::SourceBuffer>(991, "events/test.txt", "events/test.txt", body);
    parser::ParseArtifact artifact;
    if (!parsers.All().front().parseSource(source, diagnostics, artifact)) return {};
    const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
    return document ? *document : nullptr;
}

bool CheckInlineEffects(host::StandaloneSession& session, const runtime::SemanticEffectArguments& arguments, bool algorithm = false)
{
    const std::string read = "{ field = { source = component component = dillen.country.sentiment name = dissent context = origin } }";
    const auto apply = [&](const std::string& target, const std::string& argument) {
        return "apply_effect = { library = sample.inline.library operator = capture target = " + target + " argument = " + argument + " }";
    };
    const std::string graph = "instantiate_graph = { nodes = { node = { entity_type = dillen.country "
        "definition = sample.event.subject ordinal = 900001 bind = newborn } } body = { scope = { root = current } sequence = { "
        + apply("newborn", read) + " } } }";
    const std::string writes = "set_component_field = { component = dillen.country.sentiment field = dissent value = 12.0 } ";
    const auto compile = [&](const std::string& sequence, const std::string& guard,
                             kernel::AlgorithmSemanticContextTransaction& transaction) {
        const auto layoutSource = std::make_shared<const parser::SourceBuffer>(992, "inline.dsource", "inline.dsource", R"(
            source_layout = {
                binding = {
                    name = sample.inline pattern = inline.txt content_type = sample.inline mode = document
                    interaction = { item_path = call identity = field:id subject_type = dillen.country effect = effect }
                    operator = {
                        name = compose role = effect argument_type = boolean
                        body = { scope = { root = current name = origin } sequence = { )" + sequence + R"( } }
                    }
                }
                binding = {
                    name = sample.inline.library pattern = library.txt content_type = sample.library mode = document
                    operator = {
                        name = capture role = effect argument_type = decimal
                        body = {
                            scope = { root = current name = origin }
                            )" + guard + R"(
                            sequence = {
                                set_component_field = { component = dillen.country.sentiment field = dissent value = 50.0 }
                                set_component_field = {
                                    component = dillen.country.sentiment field = dissent
                                    value = { binary = { op = add left = "$argument" right = "$argument" } }
                                }
                            }
                        }
                    }
                }
            }
        )");
        parser::DiagnosticBag diagnostics;
        const auto bindingFailure = [&](const char* stage) {
            std::cerr << "Inline effect " << (algorithm ? "algorithm" : "native")
                << " binding failed at " << stage << '\n';
            for (const auto& issue : diagnostics.All()) std::cerr << parser::FormatDiagnostic(issue) << '\n';
            return false;
        };
        parser::TemplateRegistry layoutTemplates;
        parser::ParserRegistry layoutParsers;
        parser::ParseArtifact layoutArtifact;
        if (!parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)
            || !layoutParsers.Find(parser::kSourceLayoutParser)->parseSource(layoutSource, diagnostics, layoutArtifact))
            return bindingFailure("layout parsing");
        auto* bindings = layoutArtifact.As<std::vector<parser::NativeSourceBinding>>();
        if (algorithm)
        {
            if (!bindings || !parser::ResolveNativeSourceOperators(*bindings, diagnostics))
                return bindingFailure("operator resolution");
            if (bindings->empty() || bindings->front().operators.empty())
                return bindingFailure("operator library selection");
            parser::SourceBuffer source(994, "inline.dalgorithm", "inline.dalgorithm",
                "algorithm_descriptor = { name = sample.inline.algorithm version = 1 backend = declarative "
                "entry_points = { tick } semantic_program = { read_own_writes = yes tick = { effect_block = { "
                "scope = { root = current name = origin } sequence = { " + sequence + " } } } } }");
            parser::ParserCursor cursor(source, diagnostics);
            parser::ParseArtifact artifact;
            if (!authoring::ParseAlgorithmDescriptor(cursor, artifact)) return bindingFailure("algorithm parsing");
            auto* document = artifact.As<authoring::AlgorithmDescriptorDocument>();
            if (!document || !authoring::BindAlgorithmNativeEffects(*document, bindings->front().operators.front().effectLibraries, diagnostics))
                return bindingFailure("algorithm effect expansion");
            kernel::AlgorithmSemanticPredicate predicate;
            predicate.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
            predicate.literal = true;
            kernel::AlgorithmSemanticQuerySubject subject;
            subject.referenceType = kernel::StableEntityTypeId("dillen.country").value;
            subject.kind = kernel::AlgorithmSemanticScopeSubjectKind::Entity;
            kernel::AlgorithmSemanticEffectBlock entry;
            entry.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
            entry.blocks.push_back(document->value.semanticProgram->stages.at(kernel::AlgorithmEntryPoint::Tick).front().effectBlock);
            entry.sequence.push_back({kernel::AlgorithmSemanticEffectBlock::StepKind::Block, 0});
            entry.sourceSpan = entry.blocks.front().sourceSpan;
            entry.scope.sourceSpan = entry.sourceSpan;
            kernel::AlgorithmSemanticBuildReport report;
            if (!kernel::ResolveContextSemanticTransaction(predicate, entry, subject, session.Catalog(), transaction, report))
            {
                for (const auto& issue : report.issues)
                    std::cerr << "Inline algorithm resolution: " << issue.message
                        << " at source " << issue.sourceSpan.begin.source << ':'
                        << issue.sourceSpan.begin.line << ':' << issue.sourceSpan.begin.column << '\n';
                return bindingFailure("context transaction resolution");
            }
            return true;
        }
        parser::TemplateRegistry templates;
        parser::ParserRegistry parsers;
        if (!bindings || !parser::RegisterNativeSourceBindings(*bindings, templates, parsers, diagnostics)) return false;
        const auto source = std::make_shared<const parser::SourceBuffer>(993, "inline.txt", "inline.txt", "call = { id = inline effect = { compose = yes } }");
        parser::ParseArtifact artifact;
        if (!parsers.All().front().parseSource(source, diagnostics, artifact)) return false;
        const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!document || !authoring::BindNativeSourceDocument(**document, bound, diagnostics)
            || !authoring::ResolveNativeInteractionEffects(bound, session.Catalog(), diagnostics)
            || bound.size() != 1 || !bound.front().fields.back().resolvedEffect)
        {
            for (const auto& issue : diagnostics.All()) std::cerr << parser::FormatDiagnostic(issue) << '\n';
            std::cerr << "Inline effect binding failed\n";
            return false;
        }
        const auto& effects = *bound.front().fields.back().resolvedEffect;
        kernel::AlgorithmSemanticPredicate predicate;
        predicate.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
        predicate.literal = true;
        kernel::AlgorithmSemanticBuildReport report;
        return kernel::ResolveContextSemanticTransaction(predicate, effects.block, effects.subject,
            session.Catalog(), transaction, report);
    };
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 8192;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> before, after, replayed;
    if (!persistence.Save(session.Runtime(), before)) return false;
    const auto type = kernel::StableEntityTypeId("dillen.country");
    const auto born = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.event.subject"), 900001);
    const auto component = kernel::StableComponentTypeId("dillen.country.sentiment");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "dissent");
    const auto field = [&](kernel::EntityId entity) {
        const auto* record = session.World().Components().Find(entity, component);
        return record && slot ? record->values[slot->value] : kernel::MechanismValue{};
    };
    const auto sequence = writes + apply("current", read) + apply("current", read) + graph;
    kernel::AlgorithmSemanticContextTransaction transaction;
    if (!compile(sequence, {}, transaction)) return false;
    const auto applied = session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy);
    if (!applied)
    {
        std::cerr << "Inline effect execution failed: " << applied.effects.message << " " << applied.precondition.message << '\n';
        std::cerr << "Inline effect source offset: " << applied.effects.sourceSpan.begin.offset << '\n';
        return false;
    }
    if (applied.budget.instructionsConsumed == 0 || applied.budget.instructionsConsumed > policy.instructionBudget
        || applied.budget.status != runtime::AlgorithmBudgetStatus::Available
        || field(kernel::EntityId{arguments.subject->id}) != kernel::MechanismValue(48.0)
        || field(born) != kernel::MechanismValue(96.0) || !session.Runtime().PendingContextCalls().empty()
        || session.World().Tick() != 0 || !persistence.Save(session.Runtime(), after)
        || !persistence.Load(session.Runtime(), before)
        || !session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy)
        || !persistence.Save(session.Runtime(), replayed) || after != replayed
        || !persistence.Load(session.Runtime(), before))
    {
        std::cerr << "Inline effect value or replay check failed\n";
        return false;
    }
    const auto rejected = [&](const kernel::AlgorithmSemanticContextTransaction& invalid,
                              const kernel::AlgorithmExecutionPolicy& budget) {
        if (session.Runtime().ApplySemanticTransaction(invalid, arguments, 0, budget))
        {
            std::cerr << "Inline effect " << (algorithm ? "algorithm" : "native") << " unexpectedly accepted a rejected transaction\n";
            return false;
        }
        if (!persistence.Save(session.Runtime(), replayed) || replayed != before)
        {
            std::cerr << "Inline effect " << (algorithm ? "algorithm" : "native") << " rejected transaction changed the saved state\n";
            return false;
        }
        return true;
    };
    auto limited = policy;
    limited.instructionBudget = 1;
    if (!rejected(transaction, limited)) return false;
    const std::string failure = "effect_block = { scope = { root = current } require_trigger = yes trigger = { literal = no } "
        "effects = { set_component_field = { component = dillen.country.sentiment field = dissent value = 0.0 } } }";
    if (!compile(sequence + failure, {}, transaction) || !rejected(transaction, policy)) return false;
    if (!compile(writes + apply("current", read), "require_trigger = yes trigger = { literal = no }", transaction)
        || !rejected(transaction, policy)) return false;
    const std::string wrongType = "{ field = { source = component component = dillen.country.identity name = source_tag } }";
    if (compile(writes + apply("current", wrongType), {}, transaction)
        || !persistence.Save(session.Runtime(), replayed) || replayed != before)
    {
        std::cerr << "Inline effect statically mismatched argument was accepted or changed world state\n";
        return false;
    }
    const std::string missing = "{ object_get = { object = { object = {} } key = absent value_kind = decimal } }";
    if (!compile(writes + apply("current", missing), {}, transaction) || !rejected(transaction, policy))
    {
        std::cerr << "Inline effect missing argument was accepted or failed binding\n";
        return false;
    }
    return true;
}

bool CheckAdmission(host::StandaloneSession& session, const runtime::SemanticEffectArguments& arguments,
    const kernel::AlgorithmExecutionPolicy& policy)
{
    auto& runtime = session.Runtime();
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> baseline, queued, complete, replay;
    if (!persistence.Save(runtime, baseline)) return false;
    const auto trial = kernel::StableContextProgramId("sample.notice::trial");
    const auto choice = kernel::StableContextEntryId(trial, "accept");
    const auto owner = kernel::EntityId{arguments.subject->id};
    const auto component = kernel::StableComponentTypeId("dillen.country.sentiment");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "dissent");
    if (!slot) return false;
    const auto value = [&] { return session.World().Components().Find(owner, component)->values[slot->value]; };
    const auto issue = [&](const char* command) {
        return runtime.ApplyContextProgram(kernel::StableContextProgramId(command), std::nullopt, arguments, 0, policy);
    };
    if (!runtime.ApplyContextProgram(trial, choice, arguments, 0, policy) || value() != kernel::MechanismValue(13.0)
        || !persistence.Load(runtime, baseline)) return false;
    for (const auto* command : {"sample.delivery::fixed", "sample.delivery::selected"})
    {
        if (!issue(command) || value() != kernel::MechanismValue(11.0)) return false;
        const auto calls = runtime.PendingContextCalls();
        if (calls.size() != 1 || calls.front().program != trial || !calls.front().admitted) return false;
        const auto sequence = calls.front().sequence;
        if (runtime.CheckContextProgram(trial, arguments, policy).outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch
            || runtime.CheckContextCall(sequence, policy).outcome != kernel::AlgorithmSemanticPredicateOutcome::Match
            || runtime.ApplyContextProgram(trial, choice, arguments, 0, policy)
            || !persistence.Save(runtime, queued)) return false;
        auto shortPolicy = policy;
        shortPolicy.instructionBudget = 1;
        if (runtime.ApplyContextCall(sequence, choice, shortPolicy) || runtime.PendingContextCalls().size() != 1
            || value() != kernel::MechanismValue(11.0) || !runtime.ApplyContextCall(sequence, choice, policy)
            || value() != kernel::MechanismValue(13.0) || !runtime.PendingContextCalls().empty()
            || runtime.ApplyContextCall(sequence, choice, policy) || !persistence.Save(runtime, complete)) return false;
        if (!persistence.Load(runtime, queued) || !runtime.ApplyContextCall(sequence, choice, policy)
            || !persistence.Save(runtime, replay) || complete != replay) return false;
        if (!persistence.Load(runtime, queued) || !issue("sample.delivery::answer")
            || value() != kernel::MechanismValue(13.0) || !runtime.PendingContextCalls().empty()
            || !persistence.Load(runtime, baseline)) return false;
    }
    std::cout << "Admission: single common effect, changed trigger, response, rollback and replay passed\n";
    return true;
}

bool CheckPendingCalls(host::StandaloneSession& session, const runtime::SemanticEffectArguments& arguments,
    const kernel::AlgorithmExecutionPolicy& policy)
{
    auto& runtime = session.Runtime();
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> baseline, waiting, after, replayed;
    if (!persistence.Save(runtime, baseline)) return false;
    const auto program = kernel::StableContextProgramId("dillen.events::400");
    const auto choice = kernel::StableContextEntryId(program, "acknowledge");
    const auto entity = kernel::EntityId{arguments.subject->id};
    const auto sentiment = kernel::StableComponentTypeId("dillen.country.sentiment");
    const auto dissent = session.Catalog().ResolveComponentFieldSlot(sentiment, 1, "dissent");
    if (!dissent) return false;
    const auto read = [&] { return session.World().Components().Find(entity, sentiment)->values[dissent->value]; };
    kernel::WorldCommand request;
    if (!runtime.PrepareContextCall(program, arguments, 0, request)) return false;
    kernel::WorldTransaction parent;
    parent.commands = {kernel::WorldCommand::SetComponentField(entity, sentiment, *dissent, kernel::MechanismValue(12.0)), request, request};
    auto rejectedParent = parent;
    rejectedParent.commands.push_back(kernel::WorldCommand::DestroyEntity(kernel::EntityId{999999}));
    const auto revision = session.World().Revision();
    persistence::RuntimeSaveImage beforeRejection, afterRejection;
    if (!persistence.Capture(runtime, beforeRejection)) return false;
    if (runtime.ApplyImmediate(rejectedParent, 0) || !runtime.PendingContextCalls().empty()
        || session.World().Revision() != revision || !persistence.Capture(runtime, afterRejection)
        || afterRejection.nextScheduledEventSequence != beforeRejection.nextScheduledEventSequence
        || read() != kernel::MechanismValue(10.0)) return false;
    if (!runtime.ApplyImmediate(parent, 0) || !runtime.ApplyImmediate(kernel::WorldTransaction{{request}}, 0)) return false;
    const auto calls = runtime.PendingContextCalls();
    if (calls.size() != 3 || calls[0].sequence >= calls[1].sequence || calls[1].sequence >= calls[2].sequence
        || calls[0].dueTick != 0 || calls[2].program != program || read() != kernel::MechanismValue(12.0)
        || session.World().Tick() != 0 || !persistence.Save(runtime, waiting)) return false;
    auto limited = policy;
    limited.instructionBudget = 1;
    if (runtime.ApplyContextCall(calls[0].sequence, choice, limited) || runtime.PendingContextCalls().size() != 3
        || read() != kernel::MechanismValue(12.0)
        || runtime.ApplyContextCall(calls[0].sequence, std::nullopt, policy).status != runtime::SemanticTransactionStatus::EntryMissing) return false;
    for (std::size_t index = 0; index < calls.size(); ++index)
        if (!runtime.ApplyContextCall(calls[index].sequence, choice, policy)
            || read() != kernel::MechanismValue(12.0 - 2.0 * static_cast<double>(index + 1))) return false;
    if (!runtime.PendingContextCalls().empty() || !persistence.Save(runtime, after)
        || runtime.ApplyContextCall(calls[0].sequence, choice, policy).status != runtime::SemanticTransactionStatus::CallMissing
        || !persistence.Load(runtime, waiting)) return false;
    for (const auto& call : calls)
        if (!runtime.ApplyContextCall(call.sequence, choice, policy)) return false;
    if (!persistence.Save(runtime, replayed) || after != replayed || !persistence.Load(runtime, waiting) || !runtime.RunTick(1)
        || runtime.PendingContextCalls().size() != 3 || read() != kernel::MechanismValue(12.0)) return false;
    if (!persistence.Save(runtime, replayed) || !persistence.Load(runtime, replayed)) return false;
    const auto lifecycle = kernel::StableComponentTypeId("dillen.country.lifecycle");
    const auto active = session.Catalog().ResolveComponentFieldSlot(lifecycle, 1, "active");
    if (!active) return false;
    kernel::WorldTransaction deactivate;
    deactivate.commands.push_back(kernel::WorldCommand::SetComponentField(entity, lifecycle, *active, kernel::MechanismValue(false)));
    if (!runtime.ApplyImmediate(deactivate, 1)
        || runtime.ApplyContextCall(calls[0].sequence, choice, policy).status != runtime::SemanticTransactionStatus::PreconditionRejected
        || runtime.PendingContextCalls().size() != 3 || !persistence.Load(runtime, replayed)) return false;
    if (!runtime.PrepareContextCall(program, arguments, 2, request)
        || !runtime.ApplyImmediate(kernel::WorldTransaction{{request}}, 1)) return false;
    const auto future = runtime.PendingContextCalls().back();
    if (runtime.ApplyContextCall(future.sequence, choice, policy).status != runtime::SemanticTransactionStatus::CallNotReady
        || !runtime.RunTick(2) || runtime.PendingContextCalls().size() != 4 || read() != kernel::MechanismValue(12.0)) return false;
    for (const auto& call : runtime.PendingContextCalls())
        if (!runtime.ApplyContextCall(call.sequence, choice, policy)) return false;
    if (read() != kernel::MechanismValue(4.0) || !persistence.Load(runtime, waiting)) return false;
    persistence::RuntimeSaveImage invalid;
    if (!persistence.Capture(runtime, invalid)) return false;
    kernel::ContextCallPayload corrupted;
    if (!kernel::DecodeContextCall(invalid.scheduledInbox.front().payload, corrupted)) return false;
    corrupted.program = kernel::ContextProgramId{123456};
    invalid.scheduledInbox.front().payload = kernel::EncodeContextCall(corrupted);
    if (persistence.Restore(runtime, invalid) || runtime.PendingContextCalls().size() != 3
        || runtime.PrepareContextCall(corrupted.program, arguments, 0, request)) return false;
    auto invalidArguments = arguments;
    invalidArguments.subject.reset();
    if (runtime.PrepareContextCall(program, invalidArguments, 0, request)) return false;
    invalidArguments = arguments;
    invalidArguments.subject->id = 999999;
    if (!runtime.PrepareContextCall(program, invalidArguments, 0, request)
        || runtime.ApplyImmediate(kernel::WorldTransaction{{request}}, 0) || runtime.PendingContextCalls().size() != 3) return false;
    kernel::WorldTransaction removeSubject;
    removeSubject.commands.push_back(kernel::WorldCommand::DestroyEntity(entity));
    if (!runtime.ApplyImmediate(removeSubject, 0) || runtime.ApplyContextCall(calls[0].sequence, choice, policy)
        || !persistence.Save(runtime, replayed) || !persistence.Load(runtime, replayed)
        || runtime.PendingContextCalls().size() != 3 || !persistence.Load(runtime, baseline)) return false;
    auto withRole = arguments;
    const auto worldType = kernel::StableEntityTypeId("dillen.world.state");
    const auto worldEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(worldType, "sample.event.world"));
    withRole.roles = {std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, worldType.value, worldEntity.value}}};
    const auto flagProgram = kernel::StableContextProgramId("dillen.events::20990001");
    if (!runtime.PrepareContextCall(flagProgram, withRole, 0, request)
        || !runtime.ApplyImmediate(kernel::WorldTransaction{{request}}, 0)
        || !persistence.Save(runtime, replayed) || !persistence.Load(runtime, replayed)) return false;
    const auto restoredCalls = runtime.PendingContextCalls();
    if (restoredCalls.size() != 1 || restoredCalls.front().arguments.roles != withRole.roles
        || !persistence.Load(runtime, baseline)) return false;
    std::cout << "Pending context calls: same-tick duplicates, stable sequence, atomic parent/choice, revalidation, delayed readiness and replay passed\n";
    return true;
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
    const auto lifecycle = kernel::StableComponentTypeId("dillen.country.lifecycle");
    const auto active = session.Catalog().ResolveComponentFieldSlot(lifecycle, 1, "active");
    if (!active) return false;
    kernel::WorldTransaction deactivate;
    deactivate.commands.push_back(kernel::WorldCommand::SetComponentField(
        kernel::EntityId{arguments.subject->id}, lifecycle, *active, kernel::MechanismValue(false)));
    if (!session.Runtime().ApplyImmediate(deactivate, 0)) return false;
    const auto inactiveRevision = session.World().Revision();
    if (session.Runtime().ApplyContextProgram(program, entry, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::PreconditionRejected
        || read() != initial || session.World().Revision() != inactiveRevision) return false;
    kernel::WorldTransaction reactivate;
    reactivate.commands.push_back(kernel::WorldCommand::SetComponentField(
        kernel::EntityId{arguments.subject->id}, lifecycle, *active, kernel::MechanismValue(true)));
    if (!session.Runtime().ApplyImmediate(reactivate, 0)) return false;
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
    if (!original || original->interactions.size() != 3 || original->Operators().empty()) return false;
    const auto* imported = session.AuthoringSourceMap().FindDocument(original->Operators().front().declarationSpan.begin.source);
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
        || compiled->Precondition().predicate.kind != kernel::AlgorithmSemanticPredicateKind::And
        || compiled->Precondition().predicate.children.size() != 2) return false;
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
    const auto fail = [](const std::string& message)
    {
        std::cerr << "Native condition regression: " << message << '\n';
        return false;
    };
    std::ifstream input("Dillen-Game/events/source_layout.dsource", std::ios::binary);
    if (!input) return false;
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    parser::DiagnosticBag diagnostics;
    parser::ParseArtifact layoutArtifact;
    if (!parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)) return false;
    const auto* frontend = layoutParsers.Find(parser::kSourceLayoutParser);
    const auto layoutSource = std::make_shared<const parser::SourceBuffer>(992, "events/source_layout.dsource",
        "Dillen-Game/events/source_layout.dsource", text);
    if (!frontend || !frontend->parseSource(layoutSource, diagnostics, layoutArtifact)) return false;
    const auto* bindings = layoutArtifact.As<std::vector<parser::NativeSourceBinding>>();
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!bindings) return false;
    auto allBindings = *bindings;
    for (const auto* path : ::dillen::tests::NativeEventDependencies)
    {
        std::ifstream dependency(path, std::ios::binary);
        if (!dependency) return false;
        const std::string dependencyText((std::istreambuf_iterator<char>(dependency)), std::istreambuf_iterator<char>());
        const auto source = std::make_shared<const parser::SourceBuffer>(994 + static_cast<std::uint32_t>(allBindings.size()), path, path, dependencyText);
        parser::ParseArtifact artifact;
        if (!frontend->parseSource(source, diagnostics, artifact)) return false;
        const auto* imported = artifact.As<std::vector<parser::NativeSourceBinding>>();
        if (!imported) return false;
        allBindings.insert(allBindings.end(), imported->begin(), imported->end());
    }
    if (!parser::RegisterNativeSourceBindings(allBindings, templates, parsers, diagnostics)) return false;
    const auto revision = session.World().Revision();
    const auto countryType = kernel::StableEntityTypeId("dillen.country");
    const auto areaType = kernel::StableStaticDefinitionTypeId("dillen.map.area.definition");
    if (!session.Catalog().FindStaticDefinition(kernel::StableStaticDefinitionId(areaType, "dillen.map.area.definition.sample_all"))
        || session.Catalog().FindStaticDefinition(kernel::StableStaticDefinitionId(areaType, "dillen.map.area.definition.sample_unselected")))
        return fail("entity references must retain only reachable static Definitions");
    const auto regionType = kernel::StableEntityTypeId("dillen.map.region");
    const auto sourceEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(countryType, "sample.event.source"));
    const auto recipientEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(countryType, "sample.event.recipient"));
    const auto regionEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(regionType, "sample.event.region"));
    const auto worldType = kernel::StableEntityTypeId("dillen.world.state");
    const auto worldEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(worldType, "sample.event.world"));
    using Roles = std::vector<std::optional<std::vector<kernel::MechanismReference>>>;
    const Roles roles = {
        std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, countryType.value, sourceEntity.value}},
        std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, countryType.value, recipientEntity.value}},
        std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, worldType.value, worldEntity.value}}
    };
    const auto parse = [&](const std::string& body, parser::DiagnosticBag& issues) {
        parser::ParseArtifact artifact;
        const auto source = std::make_shared<const parser::SourceBuffer>(993, "events/condition_test.txt", "events/condition_test.txt", body);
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
        const bool success = document && authoring::BindNativeSourceDocument(*document, bound, issues, &session.StaticDefinitions())
            && authoring::ResolveNativeInteractionPredicates(bound, session.Catalog(), issues);
        if (!success) for (const auto& issue : issues.All()) std::cerr << parser::FormatDiagnostic(issue) << '\n';
        if (success) predicate = *bound.front().fields[1].resolvedPredicate;
        return success;
    };
    const auto evaluate = [&](const kernel::AlgorithmSemanticQueryPredicate& predicate,
                              std::optional<runtime::SemanticScopeSubject> actor, const Roles& contextRoles) {
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 2048;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{
            session.Runtime().Query(), session.Runtime().Snapshot(), session.Catalog(), budget};
        context.subject = actor;
        context.roles = contextRoles;
        return runtime::EvaluateSemanticPredicate(predicate, context);
    };
    using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
    {
        host::WorldClockBinding clock{worldEntity, kernel::StableComponentTypeId("dillen.world.clock"), 1,
            "calendar", "origin_units", "origin_tick", "initialized", "units_per_day", "units_per_tick", "month_lengths"};
        kernel::AlgorithmSemanticQueryPredicate datePredicate;
        if (!compile("country_event", "year = 7 month = 0 date = 7.1.1", datePredicate)
            || evaluate(datePredicate, subject, roles).outcome != Outcome::Fault) return fail("uninitialized clock must not guess a date");
        std::string message;
        persistence::RuntimePersistenceService storage;
        std::vector<std::uint8_t> clockBaseline;
        if (!storage.Save(session.Runtime(), clockBaseline)) return false;
        if (!host::InitializeWorldClock(session.Runtime(), {clock, {7, 1, 2, 9}}, message)
            || evaluate(datePredicate, subject, roles).outcome != Outcome::Match) return fail("native clock predicates read the declared calendar");
        kernel::AlgorithmSemanticQueryPredicate fearPredicate;
        if (!compile("country_event", "base_neutrality = 50 neutrality = 45.75 not = { neutrality = 45.76 }", fearPredicate)
            || evaluate(fearPredicate, subject, roles).outcome != Outcome::Match)
            return fail("effective neutrality subtracts the current day's threat from base neutrality");
        std::vector<std::uint8_t> before, after, replay;
        if (!storage.Save(session.Runtime(), before)
            || !compile("country_event", "month = 1", datePredicate)
            || evaluate(datePredicate, subject, roles).outcome != Outcome::NoMatch
            || !compile("country_event", "date = 7.2.1 month = 1", datePredicate)
            || evaluate(datePredicate, subject, roles).outcome != Outcome::NoMatch) return fail("date boundary before advance");
        std::uint64_t completed = 0;
        if (!host::AdvanceWorldClock(session.Runtime(), clock, 1, completed, message)
            || evaluate(datePredicate, subject, roles).outcome != Outcome::Match
            || !storage.Save(session.Runtime(), after) || !storage.Load(session.Runtime(), before)
            || evaluate(datePredicate, subject, roles).outcome != Outcome::NoMatch
            || !host::AdvanceWorldClock(session.Runtime(), clock, 1, completed, message)
            || !storage.Save(session.Runtime(), replay) || replay != after) return fail("date query/save/replay consistency");
        if (evaluate(fearPredicate, subject, roles).outcome != Outcome::NoMatch)
            return fail("previous day's threat is not current evidence");
        if (!compile("country_event", "date = 7.1.3", datePredicate)
            || evaluate(datePredicate, subject, roles).outcome != Outcome::Fault
            || !storage.Load(session.Runtime(), clockBaseline)) return fail("invalid dates must fault");
    }
    {
        kernel::AlgorithmSemanticScope selection, resolved;
        selection.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
        kernel::AlgorithmSemanticScopeStep step;
        step.relationType = kernel::StableRelationTypeId("dillen.country.owns_region");
        step.additionalRelations = {kernel::StableRelationTypeId("dillen.country.controls_region")};
        selection.steps.push_back(step);
        kernel::AlgorithmSemanticQuerySubject contract;
        contract.referenceKind = kernel::MechanismReferenceKind::Entity;
        contract.referenceType = countryType.value;
        std::uint32_t slots = 0;
        kernel::AlgorithmSemanticBuildReport report;
        if (!kernel::ResolveQuerySemanticScope(selection, contract, session.Catalog(), resolved, slots, report))
            return fail("typed relation union resolution");
        for (const auto& invalid : {"dillen.country.in_faction", "sample.unknown_relation"})
        {
            selection.steps.front().additionalRelations = {kernel::StableRelationTypeId(invalid)};
            if (kernel::ResolveQuerySemanticScope(selection, contract, session.Catalog(), resolved, slots, report))
                return fail("mistyped or missing relation alternative accepted");
        }
    }
    if (session.World().Revision() != revision) return fail("clock replay changed the initial revision");
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> saved;
    const auto savedResult = persistence.Save(session.Runtime(), saved);
    if (!savedResult) return fail("save before ownership fixture: " + savedResult.message);
    const auto ownership = kernel::StableRelationTypeId("dillen.country.owns_region");
    const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
    const auto neighbor = [&](const char* name) {
        return kernel::StableEntityId(kernel::StableEntityDefinitionId(regionType, name));
    };
    const auto sourceLand = neighbor("sample.event.neighbor_631");
    const auto recipientLand = neighbor("sample.event.neighbor_633");
    const auto subjectLand = neighbor("sample.event.neighbor_634");
    kernel::AlgorithmSemanticQueryPredicate predicate;
    if (!compile("country_event", "exists = CHI exists = no not = { exists = JAP } controls = 630", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match)
        return fail("control without ownership must not count as existence");
    kernel::WorldTransaction territory;
    territory.commands.push_back(kernel::WorldCommand::AddRelation(ownership, sourceEntity, sourceLand));
    territory.commands.push_back(kernel::WorldCommand::AddRelation(ownership, recipientEntity, recipientLand));
    territory.commands.push_back(kernel::WorldCommand::AddRelation(ownership, kernel::EntityId{subject.id}, subjectLand));
    territory.commands.push_back(kernel::WorldCommand::AddRelation(
        kernel::StableRelationTypeId("dillen.map.borders"), subjectLand, sourceLand));
    std::vector<std::uint8_t> populated;
    if (!session.Runtime().ApplyImmediate(territory, 0) || !persistence.Save(session.Runtime(), populated))
        return fail("populate sovereign territory for ownership and neighbor predicates");
    const auto populatedRevision = session.World().Revision();
    for (const auto& clause : std::vector<std::pair<std::string, Outcome>>{
            {"tag = JAP", kernel::AlgorithmSemanticPredicateOutcome::Match},
            {"tag = CHI", kernel::AlgorithmSemanticPredicateOutcome::NoMatch},
            {"exists = CHI", Outcome::Match}, {"exists = JAP", Outcome::Match},
            {"exists = yes", Outcome::Match}, {"exists = no", Outcome::NoMatch},
            {"exists = ZZZ", Outcome::NoMatch}, {"exists = REB", Outcome::NoMatch},
            {"energy = 5.5", Outcome::Match}, {"energy = 5.6", Outcome::NoMatch},
            {"CHI = { energy = 0 }", Outcome::NoMatch},
            {"government_in_exile = no", Outcome::Match},
            {"government_in_exile = yes", Outcome::NoMatch},
            {"base_neutrality = 50 national_unity = 60", Outcome::Match},
            {"CHI = { neutrality = 0 base_neutrality = 50 }", Outcome::Match},
            {"CHI = { base_neutrality = 50.01 }", Outcome::NoMatch},
            {"foreign_minister = 6001", Outcome::NoMatch}, {"armament_minister = 6001", Outcome::NoMatch},
            {"minister_of_security = 6001", Outcome::NoMatch}, {"minister_of_intelligence = 6001", Outcome::NoMatch},
            {"chief_of_staff = 6001", Outcome::NoMatch}, {"chief_of_army = 6001", Outcome::NoMatch},
            {"chief_of_navy = 6001", Outcome::NoMatch}, {"chief_of_air = 6001", Outcome::NoMatch},
            {"630 = { air_base = 0 naval_base = 0 coastal_fort = 0 land_fort = 0 anti_air = 0 "
                "radar_station = 0 underground = 0 nuclear_reactor = 0 rocket_test = 0 industry = 0 infra = 0 }", Outcome::Match},
            {"630 = { land_fort = 1 }", Outcome::NoMatch},
            {"tag = JAP not = { tag = CHI }", kernel::AlgorithmSemanticPredicateOutcome::Match},
            {"or = { tag = CHI TAG = JAP }", kernel::AlgorithmSemanticPredicateOutcome::Match},
            {"owns = 630", Outcome::NoMatch}, {"controls = 630", Outcome::Match},
            {"is_core = 630", Outcome::NoMatch},
            {"any_owned_province = { province_id = 630 }", Outcome::NoMatch},
            {"any_owned_province = { province_id = 634 }", Outcome::Match},
            {"sample_all = { controlled_by = JAP }", Outcome::Match},
            {"SAMPLE_ALL = { controlled_by = JAP }", Outcome::Match},
            {"sample_mixed = { controlled_by = JAP }", Outcome::Match},
            {"sample_mixed = { province_id = 631 controlled_by = JAP }", Outcome::NoMatch},
            {"sample_overlap = { controlled_by = JAP }", Outcome::Match},
            {"sample_empty = {}", Outcome::NoMatch},
            {"sample_unselected = {}", Outcome::NoMatch},
            {"sample_all = {}", Outcome::Match},
            {"sample_all = { FROM = { tag = CHI } THIS = { tag = CHC } controlled_by = JAP }", Outcome::Match},
            {"CHI = { sample_all = { controller = { tag = JAP } } tag = CHI }", Outcome::Match},
            {"CHI = { any_owned_province = { province_id = 630 } }", Outcome::Match},
            {"any_owned_province = { province_id = 631 }", Outcome::NoMatch},
            {"CHI = { any_owned_province = { controlled_by = CHI } }", Outcome::Match},
            {"any_neighbor_country = { tag = CHI }", Outcome::Match},
            {"CHI = { any_neighbor_country = { tag = JAP } }", Outcome::Match},
            {"any_neighbor_country = { tag = CHC }", Outcome::NoMatch},
            {"CHC = { any_neighbor_country = { tag = JAP } }", Outcome::NoMatch},
            {"CHI = { any_neighbor_country = { tag = CHC } }", Outcome::Match},
            {"CHC = { any_neighbor_country = { tag = CHI } }", Outcome::Match},
            {"630 = { any_neighbor_province = { province_id = 633 } }", Outcome::Match},
            {"633 = { any_neighbor_province = { province_id = 631 } }", Outcome::Match},
            {"631 = { any_neighbor_province = { province_id = 633 } }", Outcome::Match},
            {"630 = { any_neighbor_province = { province_id = 630 } }", Outcome::NoMatch},
            {"any_neighbor_country = { tag = JAP }", Outcome::NoMatch},
            {"any_neighbor_country = { FROM = { tag = CHI } THIS = { tag = CHC } tag = CHI }", Outcome::Match},
            {"any_neighbor_country = { any_neighbor_country = { tag = JAP } tag = CHI }", Outcome::Match},
            {"CHI = { owns = 630 }", Outcome::Match},
            {"chi = { owns = 630 }", Outcome::Match},
            {"CHI = { controls = 630 }", Outcome::NoMatch},
            {"ZZZ = { tag = ZZZ }", Outcome::NoMatch},
            {"630 = { owned_by = CHI controlled_by = JAP }", Outcome::Match},
            {"999999 = { province_id = 999999 }", Outcome::NoMatch},
            {"CHI = { 630 = { controller = { tag = JAP } } tag = CHI } tag = JAP", Outcome::Match},
            {"CHI = { THIS = { tag = CHC } FROM = { tag = CHI } tag = CHI }", Outcome::Match},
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
        if (!compile("country_event", clause.first, predicate)) return false;
        const auto result = evaluate(predicate, subject, roles);
        if (result.outcome != clause.second || result.sourceSpan.begin.source != 993)
        {
            std::cerr << "Native condition returned the wrong outcome: " << clause.first
                << " expected=" << static_cast<int>(clause.second) << " actual=" << static_cast<int>(result.outcome)
                << " expected_source=993 actual_source=" << result.sourceSpan.begin.source
                << " " << result.message << '\n';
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
        if (!compile("province_event", clause.first, predicate)
            || evaluate(predicate, province, roles).outcome != clause.second) return fail("province clause: " + clause.first);
    }
    for (const auto* clause : {"FROM = { tag = JAP }", "not = { FROM = { tag = JAP } }",
            "THIS = { tag = JAP }"})
    {
        if (!compile("country_event", clause, predicate)
            || evaluate(predicate, subject, {}).outcome != Outcome::Missing) return fail(std::string("missing role: ") + clause);
        auto invalidRoles = roles;
        invalidRoles.front()->push_back(invalidRoles.front()->front());
        if (std::string(clause).find("FROM") != std::string::npos
            && evaluate(predicate, subject, invalidRoles).outcome != Outcome::Fault) return fail("role cardinality");
    }
    if (!compile("country_event", "FROM = { tag = CHI }", predicate)) return false;
    auto wrongType = roles;
    wrongType.front()->front().type = regionType.value;
    wrongType.front()->front().value = regionEntity.value;
    if (evaluate(predicate, subject, wrongType).outcome != Outcome::Fault) return false;
    for (const auto* clause : {"ROOT = { tag = JAP }", "FROM = JAP", "ai = unknown", "controls = invalid",
            "CHI = yes", "630 = yes", "unknown_scope = { tag = JAP }",
            "999999999999999999999999999999999999999 = { province_id = 630 }"})
    {
        parser::DiagnosticBag issues;
        const auto document = parse(std::string("country_event = { id = 1 trigger = { ") + clause + " } }", issues);
        std::vector<authoring::BoundNativeInteraction> rejected;
        if (!document || authoring::BindNativeSourceDocument(*document, rejected, issues, &session.StaticDefinitions())
            || !rejected.empty() || !issues.HasErrors()) return fail(std::string("invalid clause accepted: ") + clause);
    }
    parser::DiagnosticBag mismatch;
    const auto document = parse("country_event = { id = 1 trigger = { controller = { tag = JAP } } }", mismatch);
    std::vector<authoring::BoundNativeInteraction> bound;
    if (!document || !authoring::BindNativeSourceDocument(*document, bound, mismatch)
        || authoring::ResolveNativeInteractionPredicates(bound, session.Catalog(), mismatch)
        || bound.front().fields[1].resolvedPredicate || mismatch.All().empty()
        || mismatch.All().front().span.begin.source != 993) return fail("controller type diagnostic");
    if (session.World().Revision() != populatedRevision) return fail("query changed world revision");
    const auto lifecycle = kernel::StableComponentTypeId("dillen.country.lifecycle");
    const auto active = session.Catalog().ResolveComponentFieldSlot(lifecycle, 1, "active");
    if (!active) return false;
    const auto activityIs = [&](kernel::EntityId country, bool expected) {
        const auto* value = session.Runtime().Query().Components().FindField(country, lifecycle, *active);
        return value && *value == kernel::MechanismValue(expected);
    };
    kernel::WorldTransaction deactivate;
    deactivate.commands.push_back(kernel::WorldCommand::SetComponentField(
        sourceEntity, lifecycle, *active, kernel::MechanismValue(false)));
    if (!session.Runtime().ApplyImmediate(deactivate, 0)
        || !activityIs(sourceEntity, false)
        || !compile("country_event", "FROM = { tag = CHI } CHI = { tag = CHI }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !compile("country_event", "not = { FROM = { tag = CHI } }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !compile("country_event", "exists = CHI", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match)
        return fail("territorial existence must not depend on the lifecycle flag");
    kernel::WorldTransaction loseLand;
    loseLand.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(ownership, sourceEntity, regionEntity)));
    loseLand.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(ownership, sourceEntity, sourceLand)));
    if (!session.Runtime().ApplyImmediate(loseLand, 0)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !compile("country_event", "CHI = { owns = 630 }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !compile("country_event", "any_neighbor_country = {}", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !persistence.Load(session.Runtime(), populated)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved) || session.World().Revision() != revision)
        return fail("territorial loss and reload");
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
        || !compile("country_event", "sample_mixed = { controlled_by = JAP }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !compile("country_event", "sample_all = { controlled_by = JAP }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match)
        return fail("a remaining matching area member must suffice");
    kernel::WorldTransaction removeLast;
    removeLast.commands.push_back(kernel::WorldCommand::RemoveRelation(
        kernel::StableRelationId(control, kernel::EntityId{subject.id}, subjectLand)));
    if (!session.Runtime().ApplyImmediate(removeLast, 0)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !persistence.Load(session.Runtime(), saved)) return fail("relation mutation and reload");
    if (evaluate(predicate, subject, roles).outcome != Outcome::Match) return fail("query after reload");
    const auto applyCore = [&](const std::string& body, bool expected, const Roles* explicitRoles = nullptr)
    {
        parser::DiagnosticBag issues;
        const auto source = parse("country_event = { id = core_effects trigger = { tag = JAP } option = { option_id = apply name = DISPLAY " + body + " } }", issues);
        if (!source) return false;
        source->interactions.front().layout.commitPredicateFields = {"trigger"};
        std::vector<authoring::BoundNativeInteraction> boundCore;
        kernel::AlgorithmSemanticContextTransaction coreTransaction;
        if (!authoring::BindNativeSourceDocument(*source, boundCore, issues, &session.StaticDefinitions())
            || !authoring::ResolveNativeInteractionTransaction(boundCore.front(), "apply", session.Catalog(), coreTransaction, issues))
        {
            for (const auto& issue : issues.All()) std::cerr << parser::FormatDiagnostic(issue) << '\n';
            return false;
        }
        runtime::SemanticEffectArguments arguments;
        arguments.subject = subject;
        arguments.roles = explicitRoles ? *explicitRoles : roles;
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 4096;
        const auto beforeCore = session.World().Revision();
        const auto result = session.Runtime().ApplySemanticTransaction(coreTransaction, arguments, 0, policy);
        if (static_cast<bool>(result) != expected)
            return fail("core effect application: " + result.effects.message);
        return expected || session.World().Revision() == beforeCore;
    };
    const auto rebelType = kernel::StableEntityTypeId("dillen.rebel");
    const auto rebel = kernel::StableEntityId(kernel::StableEntityDefinitionId(rebelType, "sample.event.rebel"));
    const auto rebelControl = kernel::StableRelationTypeId("dillen.rebel.controls_region");
    const auto outage = kernel::StableComponentTypeId("dillen.supply.outage");
    const auto queuedSlot = session.Catalog().ResolveComponentFieldSlot(outage, 1, "queued");
    const auto outageIs = [&](bool expected) {
        if (!queuedSlot) return false;
        const auto* value = session.Runtime().Query().Components().FindField(regionEntity, outage, *queuedSlot);
        return value && *value == kernel::MechanismValue(expected);
    };
    const auto nationalismIs = [&](std::int64_t expected) {
        const auto component = kernel::StableComponentTypeId("dillen.map.strategic");
        const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "nationalism_milli");
        if (!slot) return false;
        const auto* value = session.Runtime().Query().Components().FindField(regionEntity, component, *slot);
        return value && *value == kernel::MechanismValue(expected);
    };
    const auto tracedTransfer = [&] {
        const auto component = kernel::StableComponentTypeId("dillen.script.variables");
        const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "variables");
        if (!slot) return false;
        const auto* value = session.Runtime().Query().Components().FindField(regionEntity, component, *slot);
        return value && *value == kernel::MechanismValue(kernel::MechanismValue::Object{
            {"country", kernel::MechanismValue(true)}, {"rebel", kernel::MechanismValue(true)}});
    };
    const auto byOwner = [](std::string_view commands) {
        return "CHI = { any_owned = { limit = { province_id = 630 } " + std::string(commands) + " } }";
    };
    if (!applyCore("630 = { secede_province = CHC }", true) || !outageIs(false) || !nationalismIs(0)
        || !session.World().Relations().Find(kernel::StableRelationId(ownership, sourceEntity, regionEntity))
        || !session.World().Relations().Find(kernel::StableRelationId(control, kernel::EntityId{subject.id}, regionEntity))
        || !persistence.Load(session.Runtime(), saved)) return fail("third party must not secede a province it cannot give");
    for (const auto* effect : {"change_controller = CHI", "secede_province = CHI"})
    {
        kernel::WorldTransaction rebelOccupies;
        rebelOccupies.commands.push_back(kernel::WorldCommand::RemoveRelation(
            kernel::StableRelationId(control, kernel::EntityId{subject.id}, regionEntity)));
        rebelOccupies.commands.push_back(kernel::WorldCommand::AddRelation(rebelControl, rebel, regionEntity));
        if (!session.Runtime().ApplyImmediate(rebelOccupies, 0)) return fail("rebel occupation fixture");
        std::vector<std::uint8_t> occupied, transferred, continued;
        if (!persistence.Save(session.Runtime(), occupied) || !outageIs(false)
            || !applyCore(byOwner(effect), true)
            || !outageIs(true)
            || !tracedTransfer()
            || session.World().Relations().Find(kernel::StableRelationId(rebelControl, rebel, regionEntity))
            || !session.World().Relations().Find(kernel::StableRelationId(control, sourceEntity, regionEntity))
            || !persistence.Save(session.Runtime(), transferred)
            || !persistence.Load(session.Runtime(), occupied)
            || !applyCore(byOwner(effect), true)
            || !persistence.Save(session.Runtime(), continued) || transferred != continued
            || !persistence.Load(session.Runtime(), saved)) return fail("rebel to country control transfer and reload");
        kernel::WorldTransaction ambiguousControl;
        ambiguousControl.commands.push_back(kernel::WorldCommand::AddRelation(rebelControl, rebel, regionEntity));
        if (!session.Runtime().ApplyImmediate(ambiguousControl, 0)
            || !persistence.Save(session.Runtime(), occupied)
            || !applyCore("dissent = 1 630 = { " + std::string(effect) + " }", false)
            || !persistence.Save(session.Runtime(), continued) || occupied != continued
            || !persistence.Load(session.Runtime(), saved)) return fail("ambiguous military control must roll back whole transaction");
    }
    if (!compile("country_event", "630 = { owned_by = FROM } CHC = { tag = THIS }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match) return fail("role identity predicate before effects");
    if (evaluate(predicate, subject, {}).outcome != Outcome::Missing) return fail("role identity missing policy");
    if (!applyCore(byOwner("add_core = FROM secede_province = THIS change_controller = FROM"), true)
        || !activityIs(sourceEntity, false)
        || !nationalismIs(13000)
        || !compile("country_event", "630 = { owned_by = THIS controlled_by = FROM } not = { exists = CHI }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match) return fail("role relation predicate and source lifecycle after transfer");
    if (!session.World().Relations().Find(kernel::StableRelationId(control, sourceEntity, regionEntity))
        || !compile("country_event", "not = { 630 = { controller = { tag = CHI } } }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !persistence.Load(session.Runtime(), saved)) return fail("dynamic role targets must preserve province Scope and explicit recipient");
    const Roles missingRoles;
    if (!applyCore("dissent = 1 630 = { secede_province = FROM }", false, &missingRoles)
        || !applyCore("dissent = 1 630 = { secede_province = \"FROM\" }", false))
        return fail("missing role and quoted literal target must reject the whole transaction");
    std::vector<std::uint8_t> unchangedRoleFailure;
    if (!persistence.Save(session.Runtime(), unchangedRoleFailure) || unchangedRoleFailure != saved)
        return fail("role target failure changed serialized state");
    if (!applyCore(byOwner("secede_province = this"), true)
        || !compile("country_event", "630 = { owned_by = THIS controlled_by = THIS }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)) return fail("role target case matching and rollback baseline");
    if (!applyCore("country_event = 400 country_event = 400 CHI = { country_event = 400 }", true))
        return fail("native context calls did not lower");
    const auto nativeCalls = session.Runtime().PendingContextCalls();
    if (nativeCalls.size() != 3 || nativeCalls[0].dueTick != 0 || nativeCalls[0].sequence >= nativeCalls[1].sequence
        || nativeCalls[2].arguments.subject->id != sourceEntity.value
        || !nativeCalls[2].arguments.roles[0] || nativeCalls[2].arguments.roles[0]->front().value != subject.id
        || !nativeCalls[2].arguments.roles[1] || nativeCalls[2].arguments.roles[1]->front().value != sourceEntity.value
        || nativeCalls[2].arguments.roles.size() != 3 || !nativeCalls[2].arguments.roles[2]
        || nativeCalls[2].arguments.roles[2]->front().value != worldEntity.value)
        return fail("nested calls must retain explicit parent source and selected recipient");
    std::vector<std::uint8_t> queued, chosen, replayed;
    kernel::AlgorithmExecutionPolicy callPolicy;
    callPolicy.instructionBudget = 4096;
    const auto option = kernel::StableContextEntryId(kernel::StableContextProgramId("dillen.events::400"), "acknowledge");
    if (!persistence.Save(session.Runtime(), queued)
        || !session.Runtime().ApplyContextCall(nativeCalls[0].sequence, option, callPolicy)
        || !persistence.Save(session.Runtime(), chosen) || !persistence.Load(session.Runtime(), queued)
        || !session.Runtime().ApplyContextCall(nativeCalls[0].sequence, option, callPolicy)
        || !persistence.Save(session.Runtime(), replayed) || chosen != replayed
        || !persistence.Load(session.Runtime(), saved)
        || !applyCore("country_event = 400 999999 = { add_core = JAP }", false)
        || !session.Runtime().PendingContextCalls().empty()) return fail("native call atomicity and pending replay");
    {
        parser::DiagnosticBag issues;
        const auto unknown = parse("country_event = { id = unknown option = { option_id = apply country_event = 999999999 } }", issues);
        std::vector<authoring::BoundNativeInteraction> unknownBound;
        kernel::AlgorithmSemanticContextTransaction unknownTransaction;
        if (!unknown || !authoring::BindNativeSourceDocument(*unknown, unknownBound, issues)
            || authoring::ResolveNativeInteractionTransaction(unknownBound.front(), "apply", session.Catalog(), unknownTransaction, issues))
            return fail("unknown called program must fail resolution");
    }
    for (const auto* unsupported : {"country_event = { id = 400 days = 1 }", "province_event = { id = 18050 days = 1 }",
            "add_country_modifier = { name = us_new_deal }"})
    {
        parser::DiagnosticBag issues;
        const auto document = parse("country_event = { id = unsupported option = { option_id = apply "
            + std::string(unsupported) + " } }", issues);
        std::vector<authoring::BoundNativeInteraction> bound;
        if (!document || authoring::BindNativeSourceDocument(*document, bound, issues) || !issues.HasErrors()
            || !bound.empty() || !session.Runtime().PendingContextCalls().empty())
            return fail("unsupported call form or missing duration must be diagnosed without partial binding");
    }
    if (!applyCore("add_core = 630 add_core = 630 add_core = 634", true)
        || !compile("country_event", "is_core = 630 is_core = 634", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore("remove_core = 630 remove_core = 630 634 = { remove_core = JAP }", true)
        || !compile("country_event", "not = { is_core = 630 } not = { is_core = 634 }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore("add_core = 630 add_core = 999999", false)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)) return fail("typed scalar core overloads and missing target rollback");
    if (!applyCore("sample_all = { add_core = JAP }", true)
        || !compile("country_event", "is_core = 630 is_core = 634", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore("sample_overlap = { remove_core = JAP } sample_empty = { add_core = JAP }", true)
        || !compile("country_event", "is_core = 630 not = { is_core = 634 }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)
        || !applyCore("sample_all = { limit = { province_id = 630 } add_core = JAP }", true)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)) return fail("named area Effects preserve membership, overlap, limit and empty selection");
    if (!applyCore(byOwner("secede_province = JAP") + " any_owned = { JAP = { dissent = 1 } }", true)
        || !compile("country_event", "dissent >= 11 dissent < 12 owns = 630 controls = 634 not = { owns = 634 }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)) return fail("any_owned must exclude provinces controlled but not owned");
    kernel::WorldTransaction occupiedNeighbor;
    occupiedNeighbor.commands.push_back(kernel::WorldCommand::AddRelation(ownership, recipientEntity, subjectLand));
    const auto variables = kernel::StableComponentTypeId("dillen.script.variables");
    const auto valuesSlot = session.Catalog().ResolveComponentFieldSlot(variables, 1, "variables");
    const auto reviewed = [&] {
        if (!valuesSlot) return false;
        const auto* value = session.Runtime().Query().Components().FindField(
            kernel::EntityId{subject.id}, variables, *valuesSlot);
        return value && *value == kernel::MechanismValue(kernel::MechanismValue::Object{
            {"cleared", kernel::MechanismValue(true)}, {"reviewed", kernel::MechanismValue(true)}});
    };
    if (!session.Runtime().ApplyImmediate(occupiedNeighbor, 0)
        || !applyCore(byOwner("secede_province = JAP") + " any_owned_province = { JAP = { dissent = 1 } }", true)
        || !compile("country_event", "dissent >= 12 dissent < 13", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore("any_owned_province = { secede_province = CHC }", true)
        || !reviewed()
        || !compile("province_event", "controlled_by = CHC owned_by = CHC 634 = { controlled_by = CHC owned_by = CHC }", predicate)
        || evaluate(predicate, province, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)) return fail("owned union deduplicates and snapshots members across ownership mutation");
    if (!applyCore("any_owned_province = { add_core = JAP secede_province = ZZZ }", false)
        || !compile("country_event", "not = { is_core = 630 } not = { is_core = 634 }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)) return fail("batch Effect rollback");
    if (!applyCore("630 = { add_core = jap add_core = JAP }", true)
        || !compile("country_event", "is_core = 630 controls = 630 not = { owns = 630 }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore("630 = { remove_core = JAP remove_core = JAP }", true)
        || !compile("country_event", "is_core = 630", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !applyCore("630 = { add_core = JAP add_core = ZZZ }", false)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !applyCore("630 = { add_core = JAP } 999999 = { add_core = JAP }", false)
        || evaluate(predicate, subject, roles).outcome != Outcome::NoMatch
        || !persistence.Load(session.Runtime(), saved)) return fail("declarative core relation, idempotence and rollback");
    kernel::WorldTransaction inactiveRecipient;
    inactiveRecipient.commands.push_back(kernel::WorldCommand::SetComponentField(
        recipientEntity, lifecycle, *active, kernel::MechanismValue(false)));
    if (!session.Runtime().ApplyImmediate(inactiveRecipient, 0)
        || !applyCore(byOwner("secede_province = CHC secede_province = ZZZ"), false)
        || !compile("country_event", "CHI = { owns = 630 } controls = 630", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore(byOwner("secede_province = chc secede_province = CHC"), true)
        || !activityIs(sourceEntity, false) || !activityIs(recipientEntity, true)
        || !compile("country_event", "630 = { owned_by = CHC controlled_by = CHC } CHC = { is_core = 630 } not = { exists = CHI }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match) return fail("ownership/control transfer and active invariants");
    std::vector<std::uint8_t> transferred, transferredAgain;
    if (!persistence.Save(session.Runtime(), transferred)
        || !persistence.Load(session.Runtime(), transferred)
        || !persistence.Save(session.Runtime(), transferredAgain) || transferred != transferredAgain
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore("630 = { secede_province = CHI }", true)
        || !activityIs(sourceEntity, true) || !activityIs(recipientEntity, false)
        || !compile("country_event", "630 = { owned_by = CHI controlled_by = CHI } not = { exists = CHC }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)) return fail("transfer reload and reactivation");
    const auto exile = session.Catalog().ResolveComponentFieldSlot(lifecycle, 1, "government_in_exile");
    if (!exile) return false;
    kernel::WorldTransaction markExile;
    markExile.commands.push_back(kernel::WorldCommand::SetComponentField(
        sourceEntity, lifecycle, *exile, kernel::MechanismValue(true)));
    if (!session.Runtime().ApplyImmediate(markExile, 0)
        || !applyCore(byOwner("secede_province = CHC"), true)
        || !activityIs(sourceEntity, true)
        || !compile("country_event", "CHI = { government_in_exile = yes not = { owns = 630 } } not = { exists = CHI }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)) return fail("government in exile retains activity without territory");
    if (!applyCore("neutrality = -1.5 national_unity = 2.5", true)
        || !compile("country_event", "base_neutrality = 48.5 national_unity = 62.5", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore("neutrality = 1 CHI = { neutrality = 1 }", true)
        || !compile("country_event", "base_neutrality = 49.5 CHI = { base_neutrality = 51 }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore("neutrality = -100", true)
        || !compile("country_event", "base_neutrality = 0 not = { base_neutrality = 0.01 }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !applyCore("neutrality = 125", true)
        || !compile("country_event", "base_neutrality = 125 not = { neutrality = 100.01 }", predicate)
        || evaluate(predicate, subject, roles).outcome != Outcome::Match
        || !persistence.Load(session.Runtime(), saved)) return fail("neutrality default, decimal deltas, lower bound and effective upper bound");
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
        {"calendar_contracts", "Dillen-Game/common/static_contracts", 0, {}, "", {}},
        {"global_flags", "Project-Dillen/tests/fixtures/native_flag_interactions/events", 0, {}, "",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_events.dpackage"}},
        {"fixture", "Project-Dillen/tests/fixtures/native_event_session", 0, {}, "", {}},
        {"map_contracts", "Dillen-Game/map/contracts", 0, {}, "", {}},
        {"area_contracts", "Dillen-Game/map/area_contracts", 0, {}, "", {}},
        {"diplomacy_contracts", "Dillen-Game/diplomacy/contracts", 0, {}, "", {}},
        {"decisions", "Project-Dillen/tests/fixtures/native_flag_interactions/decisions", 0, {}, "decisions",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "native/packages/global_flag_decisions.dpackage"}}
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
    if (std::none_of(report.diagnostics.begin(), report.diagnostics.end(), [](const auto& message) {
            return message.find("native_binding.optional_call_unavailable") != std::string::npos
                && message.find("sample.hook::unavailable") != std::string::npos;
        }))
    {
        std::cerr << "missing optional call was not reported during initialization\n";
        return 1;
    }
    if (std::none_of(report.diagnostics.begin(), report.diagnostics.end(), [](const auto& message) {
            return message.find("optional call subject does not match the target program: dillen.supply.outage::changed") != std::string::npos;
        }))
    {
        std::cerr << "cross-subject optional call was not reported during initialization\n";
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
    if (!slot || session.Catalog().ContextProgramCount() != 17
        || session.BoundNativeInteractions().size() != 17
        || !session.Catalog().FindContextProgram(kernel::StableContextProgramId("dillen.force.theatre::changed"))
        || !session.Catalog().FindContextProgram(kernel::StableContextProgramId("dillen.force.theatre::admit"))
        || !session.Catalog().FindContextProgram(kernel::StableContextProgramId("dillen.allied_objectives::clear"))
        || !session.Catalog().FindContextProgram(kernel::StableContextProgramId("dillen.supply.outage::changed"))
        || read() != kernel::MechanismValue(10.0)) return 2;
    const parser::NativeSourceDocument* original = nullptr;
    for (const auto& document : session.NativeSources())
        if (document->bindingName == "game.events.fleet") original = document.get();
    if (!original) return 3;
    for (const auto program : {lower, higher})
    {
        const auto* compiled = session.Catalog().FindContextProgram(program);
        if (!compiled || compiled->entries.size() != 1) return 3;
        const auto& predicate = compiled->entries.front().transaction.Precondition().predicate;
        const auto* source = session.AuthoringSourceMap().FindDocument(
            predicate.sourceSpan.begin.source);
        if (!source || source->canonicalPath.find("prideofthefleet.txt") == std::string::npos) return 3;
    }
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{
        kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, entity.value, {}};
    if (!CheckInlineEffects(session, arguments))
    {
        std::cerr << "Native inline Effects failed value capture, new target binding, rollback or save replay\n";
        return 27;
    }
    if (!CheckInlineEffects(session, arguments, true))
    {
        std::cerr << "Algorithm inline Effects failed value capture, new target binding, rollback or save replay\n";
        return 27;
    }
    if (!CheckNativeConditions(session, *arguments.subject))
    {
        std::cerr << "Native condition failed shared layout/Schema/world evaluation\n";
        return 17;
    }
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 512;
    if (!CheckAdmission(session, arguments, policy))
    {
        std::cerr << "Deferred admission or response contract failed\n";
        return 28;
    }
    if (!CheckPendingCalls(session, arguments, policy))
    {
        std::cerr << "Pending context invocation contract failed\n";
        return 26;
    }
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
        != kernel::AlgorithmSemanticPredicateOutcome::NoMatch
        || invoke(lower, lowerChoice).status != runtime::SemanticTransactionStatus::PreconditionRejected
        || read() != inactiveValue || session.World().Revision() != inactiveRevision || !setActive(true)) return 24;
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
