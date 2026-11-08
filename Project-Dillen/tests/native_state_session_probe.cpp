#include <cstdint>
#include <iostream>
#include <limits>

#include "mechanism_ids.hpp"
#include "fixed_point.hpp"
#include "standalone_session.hpp"
#include "runtime_persistence.hpp"

int main()
{
    using namespace dillen;
    host::StandaloneSessionConfig config;
    config.contentRoot =
        "Project-Dillen/tests/fixtures/native_state_session";
    config.requireNativeSemanticBinding = true;
    config.rulesets.root = {
        kernel::StableRulesetId("sample.native_state.root"),
        "sample.native_state.root", 1
    };
    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        std::cerr << "Uninitialized native state session failed: "
                  << report.message << '\n';
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << diagnostic << '\n';
        }
        return 1;
    }
    const auto& interactions = session.BoundNativeInteractions();
    if (interactions.size() != 1 || interactions.front().fields.size() != 5
        || !interactions.front().fields[1].resolvedPredicate
        || !interactions.front().fields[2].resolvedPredicate
        || !interactions.front().fields[3].resolvedEffect
        || !interactions.front().fields[4].resolvedEffect
        || interactions.front().commitPredicateIndices != std::vector<std::size_t>{1}
        || !interactions.front().fields[3].resolvedEffect->block.blocks.front()
            .scope.contextRole)
    {
        std::cerr << "Strict session did not resolve native predicates, effects and roles\n";
        return 10;
    }
    const kernel::EntityDefinitionId definition =
        kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId("sample.native_state.actor"),
            "sample.native_state.first"
        );
    const kernel::ComponentTypeId component =
        kernel::StableComponentTypeId("sample.native_state.values");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(
        component, 1, "count"
    );
    const auto readCount = [&]() -> const kernel::MechanismValue*
    {
        const world::ComponentRecord* record = session.World().Components().Find(
            kernel::StableEntityId(definition), component
        );
        return record && slot ? &record->values[slot->value] : nullptr;
    };
    if (!slot || !readCount()
        || *readCount() != kernel::MechanismValue(std::int64_t{0}))
    {
        std::cerr << "Native state applied without an explicit date\n";
        return 2;
    }
    parser::DiagnosticBag interactionDiagnostics;
    kernel::AlgorithmSemanticContextTransaction invocation;
    if (!authoring::ResolveNativeInteractionTransaction(interactions.front(), "select",
            session.Catalog(), invocation, interactionDiagnostics))
    {
        std::cerr << "Declared commit predicate and selected choice did not resolve\n";
        return 11;
    }
    const auto actor = kernel::StableEntityId(definition);
    const auto programId = kernel::StableContextProgramId("sample.native_state::sample");
    const auto entryId = kernel::StableContextEntryId(programId, "select");
    const auto gateId = kernel::StableContextPredicateId(programId, "gate");
    const auto displayId = kernel::StableContextPredicateId(programId, "display_gate");
    const auto* registered = session.Catalog().FindContextProgram(programId);
    if (session.Catalog().ContextProgramCount() != 1 || !registered
        || registered->entries.size() != 1 || registered->entries.front().id != entryId
        || registered->predicates.size() != 2 || !registered->precondition.resolved
        || session.Catalog().Describe(displayId) != "context_predicate.v1:sample.native_state::sample::display_gate"
        || registered->entries.front().transaction.catalogFingerprint != session.Catalog().Fingerprint()
        || session.Catalog().Describe(programId) != "context_program.v1:sample.native_state::sample"
        || session.Catalog().Describe(entryId) != "context_entry.v1:sample.native_state::sample::select") return 21;
    const auto* declarationSource = session.AuthoringSourceMap().FindDocument(registered->sourceSpan.begin.source);
    const auto* roleSource = session.AuthoringSourceMap().FindDocument(
        registered->entries.front().transaction.effects.subject.roles.front().sourceSpan.begin.source);
    if (!declarationSource || !roleSource
        || declarationSource->canonicalPath.find("interactions/story.txt") == std::string::npos
        || roleSource->canonicalPath.find("interactions/source_layout.dsource") == std::string::npos) return 24;
    const auto& frozenDisplay = registered->predicates.at(displayId);
    const auto* predicateSource = session.AuthoringSourceMap().FindDocument(
        frozenDisplay.predicate.sourceSpan.begin.source);
    if (!predicateSource || predicateSource->canonicalPath.find("interactions/story.txt") == std::string::npos
        || frozenDisplay.predicate.sourceSpan.begin.line != 4) return 31;
    auto invalidGuard = interactions.front();
    for (const auto index : {std::size_t{1}, std::size_t{3}, invalidGuard.fields.size()})
    {
        invalidGuard.commitPredicateIndices = {index};
        invalidGuard.fields[1].predicate.reset();
        parser::DiagnosticBag guardDiagnostics;
        auto staleProgram = invocation;
        if (authoring::ResolveNativeInteractionTransaction(invalidGuard, "select",
                session.Catalog(), staleProgram, guardDiagnostics)
            || staleProgram.resolved || !guardDiagnostics.HasErrors()) return 20;
    }
    const auto actorType = kernel::StableEntityTypeId("sample.native_state.actor");
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{
        kernel::AlgorithmSemanticScopeSubjectKind::Entity, actorType.value, actor.value, {}};
    arguments.roles = {std::vector<kernel::MechanismReference>{
        {kernel::MechanismReferenceKind::Entity, actorType.value, actor.value}}};
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 512;
    const auto invoke = [&] { return session.Runtime().ApplyContextProgram(
        programId, entryId, arguments, 0, policy); };
    if (session.Runtime().ApplyContextProgram(programId, std::nullopt, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::EntryMissing
        || session.Runtime().ApplyContextProgram(programId, kernel::ContextEntryId{}, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::EntryMissing
        || session.Runtime().ApplyContextProgram(kernel::ContextProgramId{}, entryId, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::ProgramMissing
        || session.Runtime().ApplyContextProgram(programId,
            kernel::StableContextEntryId(programId, "unknown"), arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::EntryMissing) return 22;
    const auto rejected = invoke();
    if (rejected.status != runtime::SemanticTransactionStatus::PreconditionRejected
        || rejected.precondition.outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch
        || rejected.commit || !rejected.effects.commands.empty()) return 12;
    const auto setCount = [&](std::int64_t value) {
        kernel::WorldTransaction transaction;
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField(
            actor, component, *slot, kernel::MechanismValue(value)));
        return session.Runtime().ApplyImmediate(transaction, 0);
    };
    if (!setCount(2)) return 13;
    const auto retainedSnapshot = session.Runtime().AcquireQuerySnapshot();
    const auto queryRevision = session.World().Revision();
    if (session.Runtime().QueryContextPredicate(programId, gateId, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Match
        || session.Runtime().QueryContextPredicate(programId, displayId, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::NoMatch
        || session.Runtime().CheckContextProgram(programId, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Match
        || session.World().Revision() != queryRevision) return 32;
    auto invalidSubject = arguments;
    invalidSubject.subject.reset();
    if (session.Runtime().QueryContextPredicate(programId, gateId, invalidSubject, policy).outcome
        != kernel::AlgorithmSemanticPredicateOutcome::Missing) return 35;
    invalidSubject.subject = arguments.subject;
    invalidSubject.subject->type = kernel::StableEntityTypeId("sample.wrong").value;
    if (session.Runtime().QueryContextPredicate(programId, gateId, invalidSubject, policy).outcome
        != kernel::AlgorithmSemanticPredicateOutcome::Fault) return 36;
    runtime::AlgorithmExecutionBudget queryBudget(policy);
    runtime::SemanticQueryContext query{
        session.Runtime().Query(), session.Runtime().Snapshot(), session.Catalog(), queryBudget};
    query.subject = arguments.subject;
    const auto initiallyEligible = runtime::EvaluateSemanticPredicate(invocation.precondition, query);
    const auto independent = runtime::EvaluateSemanticPredicate(
        *interactions.front().fields[2].resolvedPredicate, query);
    if (initiallyEligible.outcome != kernel::AlgorithmSemanticPredicateOutcome::Match
        || independent.outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch
        || !setCount(0)) return 14;
    const auto stale = invoke();
    runtime::AlgorithmExecutionBudget retainedBudget(policy);
    runtime::SemanticQueryContext retainedQuery{*retainedSnapshot, retainedSnapshot->Mechanisms(),
        session.Catalog(), retainedBudget};
    retainedQuery.subject = arguments.subject;
    retainedQuery.roles = arguments.roles;
    if (runtime::EvaluateContextProgramPredicate(programId, gateId, retainedQuery).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Match
        || session.Runtime().CheckContextProgram(programId, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::NoMatch) return 33;
    if (stale.status != runtime::SemanticTransactionStatus::PreconditionRejected
        || *readCount() != kernel::MechanismValue(std::int64_t{0}) || !setCount(2)) return 15;
    const auto revision = session.World().Revision();
    auto missingSource = arguments;
    missingSource.roles.clear();
    const auto missing = session.Runtime().ApplySemanticTransaction(invocation, missingSource, 0, policy);
    if (missing.status != runtime::SemanticTransactionStatus::EffectsRejected || missing.commit
        || !missing.effects.commands.empty() || session.World().Revision() != revision
        || *readCount() != kernel::MechanismValue(std::int64_t{2})) return 16;
    auto wrongCatalog = invocation;
    wrongCatalog.catalogFingerprint.high ^= 1;
    if (session.Runtime().ApplySemanticTransaction(wrongCatalog, arguments, 0, policy).status
        != runtime::SemanticTransactionStatus::CatalogMismatch) return 17;
    auto tiny = policy;
    tiny.instructionBudget = 1;
    const auto queryStarved = session.Runtime().QueryContextPredicate(programId, displayId, arguments, tiny);
    if (!queryStarved.budgetExceeded || queryStarved.outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault
        || queryStarved.sourceSpan.begin.source == 0) return 34;
    const auto starved = session.Runtime().ApplySemanticTransaction(invocation, arguments, 0, tiny);
    if (starved.status != runtime::SemanticTransactionStatus::PreconditionRejected
        || !starved.precondition.budgetExceeded || starved.commit) return 18;
    const auto applied = invoke();
    if (!applied || !applied.commit || !*applied.commit || applied.effects.commands.size() != 3
        || *readCount() != kernel::MechanismValue(std::int64_t{5})) return 19;
    bool incrementChecked = false;
    for (const auto& source : session.NativeSources())
    {
        if (source->interactions.empty()) continue;
        parser::NativeSourceDocument incrementSource;
        incrementSource.structured = source->structured;
        incrementSource.interactions = source->interactions;
        incrementSource.operators = source->operators;
        for (auto& declaration : incrementSource.operators)
            if (declaration.name == "counter" && declaration.role == "effect")
                declaration.properties["operation"] = "add_component_field";
        std::vector<authoring::BoundNativeInteraction> incrementInteractions;
        parser::DiagnosticBag incrementDiagnostics;
        kernel::AlgorithmSemanticContextTransaction incrementTransaction;
        if (!authoring::BindNativeSourceDocument(incrementSource, incrementInteractions, incrementDiagnostics)
            || !authoring::ResolveNativeInteractionTransaction(incrementInteractions.front(), "select",
                session.Catalog(), incrementTransaction, incrementDiagnostics)
            || !setCount(2)) return 25;
        const auto incremented = session.Runtime().ApplySemanticTransaction(
            incrementTransaction, arguments, 0, policy);
        if (!incremented || incremented.effects.commands.size() != 3
            || *readCount() != kernel::MechanismValue(std::int64_t{14})) return 26;
        const auto beforeOverflow = std::numeric_limits<std::int64_t>::max()
            / kernel::kDecimalInternalScale - 4;
        if (!setCount(beforeOverflow)) return 27;
        const auto overflowRevision = session.World().Revision();
        const auto overflowed = session.Runtime().ApplySemanticTransaction(
            incrementTransaction, arguments, 0, policy);
        if (overflowed.status != runtime::SemanticTransactionStatus::EffectsRejected
            || overflowed.commit || !overflowed.effects.commands.empty()
            || session.World().Revision() != overflowRevision
            || *readCount() != kernel::MechanismValue(beforeOverflow)) return 28;
        for (auto& declaration : incrementSource.operators)
            if (declaration.name == "counter" && declaration.role == "effect")
                declaration.properties["field"] = "settings";
        parser::DiagnosticBag invalidDiagnostics;
        if (!authoring::BindNativeSourceDocument(incrementSource, incrementInteractions, invalidDiagnostics)
            || authoring::ResolveNativeInteractionTransaction(incrementInteractions.front(), "select",
                session.Catalog(), incrementTransaction, invalidDiagnostics)
            || incrementTransaction.resolved) return 29;
        incrementChecked = true;
    }
    if (!incrementChecked) return 30;
    config.nativeStateDate = parser::NativeStateDate{1935, 12, 31};
    if (!session.Start(config, report) || !readCount()
        || *readCount() != kernel::MechanismValue(std::int64_t{9}))
    {
        std::cerr << "Native baseline was not applied: "
                  << report.message << '\n';
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << diagnostic << '\n';
        }
        return 3;
    }
    config.nativeStateDate = parser::NativeStateDate{1936, 1, 1};
    if (!session.Start(config, report) || !readCount()
        || *readCount() != kernel::MechanismValue(std::int64_t{7}))
    {
        std::cerr << "Dated native state did not override baseline: "
                  << report.message << '\n';
        return 4;
    }
    const auto settingsSlot = session.Catalog().ResolveComponentFieldSlot(
        component, 1, "settings"
    );
    const auto entriesSlot = session.Catalog().ResolveComponentFieldSlot(
        component, 1, "entries"
    );
    const auto* record = session.World().Components().Find(
        kernel::StableEntityId(definition), component
    );
    using Value = kernel::MechanismValue;
    if (!record || !settingsSlot || !entriesSlot
        || record->values[settingsSlot->value] != Value(Value::Object{
            {"retained", Value(true)},
            {"nested", Value(Value::Object{
                {"first", Value(std::int64_t{1})},
                {"second", Value(std::int64_t{2})}})}})
        || record->values[entriesSlot->value] != Value(Value::List{
            Value(std::int64_t{0}), Value(std::int64_t{1}),
            Value(std::int64_t{2})}))
    {
        std::cerr << "Structured native state was not merged at startup\n";
        return 6;
    }
    const auto amountsSlot = session.Catalog().ResolveComponentFieldSlot(component, 1, "amounts");
    const auto markersSlot = session.Catalog().ResolveComponentFieldSlot(component, 1, "markers");
    if (!markersSlot || record->values[markersSlot->value] != Value(Value::Object{
            {"retained", Value(true)}, {"second", Value(true)}})) return 44;
    const auto originSlot = session.Catalog().ResolveComponentFieldSlot(component, 1, "origin");
    if (!amountsSlot || !originSlot
        || record->values[amountsSlot->value] != Value(Value::Object{
            {"power", Value(2.5)}, {"capacity", Value(std::int64_t{4})}})) return 39;
    const auto& origin = std::get<Value::Object>(record->values[originSlot->value].data);
    const auto& originFields = std::get<Value::Object>(origin.at("fields").data);
    const auto status = [&](const std::string& key) {
        return std::get<std::string>(std::get<Value::Object>(originFields.at(key).data).at("status").data);
    };
    if (status("credit") != "missing" || status("power") != "applied" || status("pending") != "unbound"
        || origin.at("as_of") != Value(Value::List{Value(std::int64_t{1936}), Value(std::int64_t{1}), Value(std::int64_t{1})})
        || std::get<Value::List>(std::get<Value::Object>(originFields.at("power").data).at("assignments").data).size() != 2) return 40;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> saved, restored;
    if (!persistence.Save(session.Runtime(), saved)) return 41;
    const auto expectedOrigin = record->values[originSlot->value];
    host::StandaloneSession restoredSession;
    auto restoredConfig = config;
    restoredConfig.nativeStateDate = parser::NativeStateDate{1935, 1, 1};
    if (!restoredSession.Start(restoredConfig, report)
        || !persistence.Load(restoredSession.Runtime(), saved)
        || !persistence.Save(restoredSession.Runtime(), restored) || restored != saved) return 42;
    const auto* restoredRecord = restoredSession.World().Components().Find(kernel::StableEntityId(definition), component);
    if (!restoredRecord || restoredRecord->values[originSlot->value] != expectedOrigin
        || restoredRecord->values[markersSlot->value] != record->values[markersSlot->value]
        || restoredRecord->values[amountsSlot->value] != record->values[amountsSlot->value]) return 43;
    config.nativeStateDate = parser::NativeStateDate{1937, 1, 1};
    if (session.Start(config, report) || session.IsReady()
        || report.status != host::StandaloneSessionStatus::NativeStateBindFailed)
    {
        std::cerr << "Cross-document conflict left a partial native state session\n";
        return 7;
    }
    bool conflictReported = false;
    for (const std::string& diagnostic : report.diagnostics)
    {
        if (diagnostic.find("native_state.cross_document_conflict")
                != std::string::npos
            && diagnostic.find("history/actors/") != std::string::npos)
            conflictReported = true;
    }
    if (!conflictReported)
    {
        std::cerr << "Cross-document conflict lost its source location\n";
        return 8;
    }
    config.nativeStateDate = parser::NativeStateDate{1935, 1, 1};
    if (!session.Start(config, report) || !readCount()
        || *readCount() != Value(std::int64_t{9}))
    {
        std::cerr << "Session could not restart cleanly after a state conflict\n";
        return 9;
    }
    config.nativeStateDate = parser::NativeStateDate{1936, 0, 1};
    if (session.Start(config, report) || session.IsReady()
        || report.status != host::StandaloneSessionStatus::InvalidConfiguration)
    {
        std::cerr << "Invalid native state date was accepted\n";
        return 5;
    }
    std::cout << "Native state session probe: passed\n";
    config.nativeStateDate.reset();
    config.requireNativeSemanticBinding = false;
    if (!session.Start(config, report) || session.Catalog().ContextProgramCount() != 1
        || !setCount(2) || !invoke() || *readCount() != kernel::MechanismValue(std::int64_t{5})) return 23;
    host::StandaloneSessionConfig generated;
    generated.contentRoot = "Project-Dillen/tests/fixtures/native_static_definition";
    generated.rulesets.root = {kernel::StableRulesetId("sample.static.root"), "sample.static.root", 1};
    host::StandaloneSession initialized;
    if (initialized.Start(generated, report) || initialized.IsReady()
        || report.status != host::StandaloneSessionStatus::InvalidConfiguration) return 34;
    generated.nativeStateDate = parser::NativeStateDate{1, 1, 1};
    if (!initialized.Start(generated, report) || initialized.World().Entities().Size() != 5)
    {
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return 35;
    }
    const auto readinessType = kernel::StableComponentTypeId("sample.readiness");
    const auto readinessSlot = initialized.Catalog().ResolveComponentFieldSlot(readinessType, 1, "ready");
    if (!readinessSlot) return 36;
    for (const auto& entity : initialized.World().Entities().All())
    {
        if (entity.second.type != kernel::StableEntityTypeId("sample.actor")) continue;
        const auto* record = initialized.World().Components().Find(entity.first, readinessType);
        if (!record || record->values[readinessSlot->value] != Value(true)) return 37;
    }
    if (!initialized.Start(generated, report) || initialized.World().Entities().Size() != 5) return 38;
    const auto generatedIdentityType = kernel::StableComponentTypeId("sample.identity");
    const auto selectedSlot = initialized.Catalog().ResolveComponentFieldSlot(generatedIdentityType, 1, "selected");
    const auto selectedActor = kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("sample.actor"), "sample.actor.a"));
    const auto* selectedRecord = initialized.World().Components().Find(selectedActor, generatedIdentityType);
    const auto staticType = kernel::StableStaticDefinitionTypeId("sample.static.country");
    const auto expectedReference = Value(kernel::MakeStaticDefinitionReference(staticType,
        kernel::StableStaticDefinitionId(staticType, "sample.country.shared")));
    if (!selectedSlot || !selectedRecord || selectedRecord->values[selectedSlot->value] != expectedReference) return 45;
    if (!persistence.Save(initialized.Runtime(), saved) || !persistence.Load(initialized.Runtime(), saved)
        || !persistence.Save(initialized.Runtime(), restored) || restored != saved) return 46;
    const auto personType = kernel::StableEntityTypeId("sample.person");
    const auto personComponent = kernel::StableComponentTypeId("sample.person.state");
    const auto personValues = initialized.Catalog().ResolveComponentFieldSlot(personComponent, 1, "values");
    const auto personOrigin = initialized.Catalog().ResolveComponentFieldSlot(personComponent, 1, "origin");
    if (!personValues || !personOrigin) return 47;
    const auto readPerson = [&](const host::StandaloneSession& current, const std::string& id) {
        return current.World().Components().Find(kernel::StableEntityId(
            kernel::StableEntityDefinitionId(personType, "sample.person." + id)), personComponent);
    };
    const auto* firstPerson = readPerson(initialized, "7");
    const auto* secondPerson = readPerson(initialized, "8");
    if (!firstPerson || !secondPerson || readPerson(initialized, "9") || readPerson(initialized, "10")
        || firstPerson->values[personValues->value] != Value(Value::Object{{"number", Value(2.5)}})
        || secondPerson->values[personValues->value] != Value(Value::Object{})) return 48;
    const auto& personSource = std::get<Value::Object>(firstPerson->values[personOrigin->value].data);
    const auto& personFields = std::get<Value::Object>(personSource.at("fields").data);
    if (personSource.at("path") != Value("people/a.txt")
        || personSource.at("record_identity") != Value("7")
        || personSource.at("record_line") != Value(std::int64_t{7})
        || std::get<Value::Object>(personFields.at("rank").data).at("status") != Value("missing")) return 49;
    for (const auto year : {std::uint32_t{2}, std::uint32_t{3}})
    {
        generated.nativeStateDate = parser::NativeStateDate{year, 1, 1};
        if (!initialized.Start(generated, report)) return 50;
        firstPerson = readPerson(initialized, "7");
        secondPerson = readPerson(initialized, "8");
        if (!firstPerson || !secondPerson || firstPerson->values[personValues->value] != Value(Value::Object{
                {"number", Value(2.5)}, {"rank", Value(std::int64_t{year == 2 ? 4 : 0})}})
            || secondPerson->values[personValues->value] != Value(Value::Object{})) return 51;
    }
    if (!persistence.Save(initialized.Runtime(), saved)) return 52;
    generated.nativeStateDate = parser::NativeStateDate{1, 1, 1};
    if (!initialized.Start(generated, report) || !persistence.Load(initialized.Runtime(), saved)
        || !persistence.Save(initialized.Runtime(), restored) || restored != saved) return 53;
    return 0;
}
