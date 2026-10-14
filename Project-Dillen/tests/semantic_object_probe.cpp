#include <iostream>
#include <limits>
#include <string>

#include "authoring_parser.hpp"
#include "standalone_session.hpp"

namespace {

using namespace dillen;

bool ParseBlock(const std::string& text, kernel::AlgorithmSemanticEffectBlock& output)
{
    parser::SourceBuffer source(994, "algorithms/selection.dalgorithm", "algorithms/selection.dalgorithm",
        "algorithm_descriptor = { name = sample.selection version = 1 backend = declarative entry_points = { tick } "
        "semantic_program = { tick = { effect_block = " + text + " } } }");
    parser::DiagnosticBag diagnostics;
    parser::ParserCursor cursor(source, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParseAlgorithmDescriptor(cursor, artifact) || diagnostics.HasErrors()) return false;
    const auto* document = artifact.As<authoring::AlgorithmDescriptorDocument>();
    if (!document || !document->value.semanticProgram) return false;
    output = document->value.semanticProgram->stages.begin()->second.front().effectBlock;
    return true;
}

bool ParseExpression(const std::string& text, kernel::AlgorithmSemanticExpression& output)
{
    parser::SourceBuffer source(993, "algorithms/object.dalgorithm", "algorithms/object.dalgorithm",
        "algorithm_descriptor = { name = sample.object version = 1 backend = declarative entry_points = { tick } "
        "semantic_program = { tick = { effect_block = { scope = { root = subject required_entity_type = sample.native_state.actor } effects = { "
        "set_component_field = { component = sample.native_state.values field = settings value = " + text + " } } } } } }");
    parser::DiagnosticBag diagnostics;
    parser::ParserCursor cursor(source, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParseAlgorithmDescriptor(cursor, artifact) || diagnostics.HasErrors()) return false;
    const auto* document = artifact.As<authoring::AlgorithmDescriptorDocument>();
    if (!document || !document->value.semanticProgram) return false;
    if (document->value.semanticProgram->stages.begin()->second.front().effectBlock.scope.requiredEntityType
        != kernel::StableEntityTypeId("sample.native_state.actor")) return false;
    output = *document->value.semanticProgram->stages.begin()->second.front().effectBlock.effects.front().operand;
    return true;
}

}

int main()
{
    host::StandaloneSessionConfig config;
    config.contentRoot = "Project-Dillen/tests/fixtures/native_state_session";
    config.rulesets.root = {kernel::StableRulesetId("sample.native_state.root"), "sample.native_state.root", 1};
    host::StandaloneSession session;
    host::StandaloneSessionReport sessionReport;
    if (!session.Start(config, sessionReport)) return 1;
    const auto type = kernel::StableEntityTypeId("sample.native_state.actor");
    const auto entity = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.native_state.first"));
    kernel::AlgorithmSemanticQuerySubject subject;
    subject.referenceType = type.value;
    using Value = kernel::MechanismValue;
    const auto resolve = [&](const std::string& expression, Value expected,
                             kernel::AlgorithmSemanticQueryPredicate& output) {
        kernel::AlgorithmSemanticPredicate predicate;
        predicate.kind = kernel::AlgorithmSemanticPredicateKind::Compare;
        if (!ParseExpression(expression, predicate.left)) return false;
        kernel::AlgorithmSemanticExpressionNode constant;
        constant.constant = std::move(expected);
        predicate.right.nodes.push_back(std::move(constant));
        predicate.right.root = 0;
        kernel::AlgorithmSemanticBuildReport report;
        return kernel::ResolveQuerySemanticPredicate(predicate, subject, session.Catalog(), output, report);
    };
    const auto evaluate = [&](const kernel::AlgorithmSemanticQueryPredicate& predicate, std::uint32_t budgetSize = 512) {
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = budgetSize;
        runtime::AlgorithmExecutionBudget budget(policy);
        runtime::SemanticQueryContext context{session.Runtime().Query(), session.Runtime().Snapshot(), session.Catalog(), budget};
        context.subject = runtime::SemanticScopeSubject{
            kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, entity.value, {}};
        return runtime::EvaluateSemanticPredicate(predicate, context);
    };
    const auto check = [&](const std::string& expression, Value expected) {
        kernel::AlgorithmSemanticQueryPredicate predicate;
        return resolve(expression, std::move(expected), predicate)
            && evaluate(predicate).outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
    };
    const std::string settings = "{ field = { source = component component = sample.native_state.values name = settings } }";
    const std::string dynamicKey = "{ field = { source = component component = sample.native_state.identity name = code } }";
    if (!check("{ object_set = { object = " + settings + " key = sidebar value = { constant = { object = { width = 260 visible = no } } } } }",
            Value(Value::Object{{"retained", Value(true)}, {"sidebar", Value(Value::Object{
                {"width", Value(std::int64_t{260})}, {"visible", Value(false)}})}}))
        || !check("{ object_erase = { object = " + settings + " key = absent } }",
            Value(Value::Object{{"retained", Value(true)}}))
        || !check("{ object_set = { object = " + settings + " key = retained value = no } }",
            Value(Value::Object{{"retained", Value(false)}}))) return 2;
    const std::string bins = "{ object_set = { object = { constant = { object = { reserve = 8 } } } key = "
        + dynamicKey + " value = { constant = { list = { 2 3 } } } } }";
    if (!check(bins, Value(Value::Object{{"reserve", Value(std::int64_t{8})},
            {"ABC", Value(Value::List{Value(std::int64_t{2}), Value(std::int64_t{3})})}}))
        || !check("{ object_contains = { object = " + bins + " key = ABC } }", Value(true))
        || !check("{ object_contains = { object = " + bins + " key = abc } }", Value(false))
        || !check("{ object_contains = { object = { constant = { object = { occupied = no } } } key = occupied } }", Value(true))
        || !check("{ object_contains = { object = { object_erase = { object = " + bins + " key = ABC } } key = ABC } }", Value(false))) return 3;
    if (!check("{ object_get = { object = " + bins + " key = reserve value_kind = integer } }", Value(std::int64_t{8}))
        || !check("{ object_get = { object = " + bins + " key = ABC value_kind = list } }",
            Value(Value::List{Value(std::int64_t{2}), Value(std::int64_t{3})}))
        || !check("{ object_get = { object = " + bins + " key = missing value_kind = decimal default = 0.0 } }", Value(0.0))) return 12;
    kernel::AlgorithmSemanticQueryPredicate read;
    if (!resolve("{ object_get = { object = " + bins + " key = missing value_kind = decimal } }", Value(0.0), read)
        || evaluate(read).outcome != kernel::AlgorithmSemanticPredicateOutcome::Missing
        || !resolve("{ object_get = { object = " + bins + " key = reserve value_kind = string default = unused } }", Value("8"), read)
        || evaluate(read).outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault) return 13;
    kernel::AlgorithmSemanticPredicate checked;
    checked.kind = kernel::AlgorithmSemanticPredicateKind::And;
    for (const auto& expression : {
            "{ object_contains = { object = " + bins + " key = missing } }",
            "{ object_get = { object = " + bins + " key = missing value_kind = decimal } }"})
    {
        kernel::AlgorithmSemanticPredicate child;
        child.kind = kernel::AlgorithmSemanticPredicateKind::Compare;
        if (!ParseExpression(expression, child.left)) return 14;
        kernel::AlgorithmSemanticExpressionNode expected;
        expected.constant = checked.children.empty() ? Value(true) : Value(0.0);
        child.right.nodes.push_back(std::move(expected));
        child.right.root = 0;
        checked.children.push_back(std::move(child));
    }
    kernel::AlgorithmSemanticBuildReport checkedReport;
    if (!kernel::ResolveQuerySemanticPredicate(checked, subject, session.Catalog(), read, checkedReport)
        || evaluate(read).outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch) return 14;
    kernel::AlgorithmSemanticPredicate typed;
    typed.kind = kernel::AlgorithmSemanticPredicateKind::Exists;
    typed.scope.emplace();
    typed.scope->root = kernel::AlgorithmSemanticScopeRootKind::Current;
    typed.scope->requiredEntityType = type;
    typed.children.push_back(checked);
    if (!kernel::ResolveQuerySemanticPredicate(typed, subject, session.Catalog(), read, checkedReport)
        || evaluate(read).outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch) return 15;
    typed.scope->requiredEntityType = kernel::StableEntityTypeId("sample.other");
    if (kernel::ResolveQuerySemanticPredicate(typed, subject, session.Catalog(), read, checkedReport)) return 15;
    for (const auto& invalid : {
            "{ object_set = { object = 1 key = data value = 2 } }",
            "{ object_contains = { object = { constant = { object = {} } } key = 5 } }",
            "{ object_contains = { object = { constant = { object = {} } } key = test stray } }",
            "{ object_erase = { object = { constant = { object = {} } } key = \"\" } }",
            "{ object_set = { object = { constant = { object = {} } } key = data } }",
            "{ object_erase = { object = { constant = { object = {} } } key = data value = 2 } }",
            "{ object_get = { object = { constant = { object = {} } } key = data } }",
            "{ object_get = { object = { constant = { object = {} } } key = data value_kind = reference } }",
            "{ object_get = { object = { constant = { object = {} } } key = data value_kind = decimal default = zero } }"})
    {
        kernel::AlgorithmSemanticQueryPredicate rejected;
        if (resolve(invalid, Value(true), rejected)) return 4;
    }
    kernel::AlgorithmSemanticQueryPredicate dynamic;
    if (!resolve("{ object_contains = { object = " + settings + " key = " + dynamicKey + " } }", Value(false), dynamic)) return 5;
    const auto component = kernel::StableComponentTypeId("sample.native_state.identity");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "code");
    if (!slot) return 5;
    kernel::WorldTransaction transaction;
    transaction.commands.push_back(kernel::WorldCommand::SetComponentField(entity, component, *slot, Value("")));
    if (!session.Runtime().ApplyImmediate(transaction, 0)
        || evaluate(dynamic).outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault) return 6;
    kernel::AlgorithmSemanticQueryPredicate copied;
    std::string many = "{ object_set = { object = { constant = { object = { ";
    for (std::size_t index = 0; index < 32; ++index) many += "member" + std::to_string(index) + " = 1 ";
    many += "} } } key = added value = yes } }";
    if (!resolve(many, Value(Value::Object{}), copied)) return 7;
    const auto exhausted = evaluate(copied, 16);
    if (exhausted.outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault || !exhausted.budgetExceeded) return 8;
    if (!check(settings, Value(Value::Object{{"retained", Value(true)}}))) return 9;
    kernel::AlgorithmSemanticEffectBlock increments;
    increments.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
    increments.scope.requiredEntityType = type;
    for (const auto& delta : {"1.5", "-0.5"})
    {
        kernel::AlgorithmSemanticEffect increment;
        increment.kind = kernel::AlgorithmSemanticEffectKind::SetComponentField;
        increment.component = kernel::StableComponentTypeId("sample.native_state.values");
        increment.fieldName = "settings";
        increment.operand.emplace();
        if (!ParseExpression("{ object_set = { object = " + settings + " key = balance value = { binary = { left = "
                "{ object_get = { object = " + settings + " key = balance value_kind = decimal default = 0.0 } }"
                " op = add right = " + delta + " } } } }", *increment.operand)) return 16;
        increments.effects.push_back(std::move(increment));
    }
    kernel::AlgorithmSemanticPredicate incrementGuard;
    incrementGuard.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
    kernel::AlgorithmSemanticContextTransaction incrementTransaction;
    kernel::AlgorithmSemanticBuildReport incrementReport;
    if (!kernel::ResolveContextSemanticTransaction(incrementGuard, increments, subject,
            session.Catalog(), incrementTransaction, incrementReport)) return 16;
    runtime::SemanticEffectArguments incrementArguments;
    incrementArguments.subject = runtime::SemanticScopeSubject{
        kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, entity.value, {}};
    kernel::AlgorithmExecutionPolicy incrementPolicy;
    incrementPolicy.instructionBudget = 512;
    const auto incrementResult = session.Runtime().ApplySemanticTransaction(incrementTransaction, incrementArguments, 0, incrementPolicy);
    if (!incrementResult.commit
        || !check(settings, Value(Value::Object{{"retained", Value(true)}, {"balance", Value(1.0)}}))) return 17;
    const auto settingsComponent = kernel::StableComponentTypeId("sample.native_state.values");
    const auto settingsSlot = session.Catalog().ResolveComponentFieldSlot(settingsComponent, 1, "settings");
    if (!settingsSlot) return 17;
    kernel::WorldTransaction restore;
    restore.commands.push_back(kernel::WorldCommand::SetComponentField(entity, settingsComponent, *settingsSlot,
        Value(Value::Object{{"retained", Value(true)}})));
    if (!session.Runtime().ApplyImmediate(restore, 0)) return 17;
    const auto stream = kernel::StableRngStreamId("sample.selection");
    const auto branchText = [&](const std::string& label)
    {
        return "effect_block = { scope = { root = current } effects = { set_component_field = { "
            "component = sample.native_state.values field = settings value = "
            "{ constant = { object = { retained = yes choice = " + label + " } } } } } } ";
    };
    kernel::AlgorithmSemanticEffectBlock choice;
    if (!ParseBlock("{ scope = { root = subject } rng_stream = sample.selection weights = { 20 30 0 } blocks = { "
            + branchText("first") + branchText("second") + branchText("never") + "} }", choice)) return 18;
    kernel::AlgorithmSemanticContextTransaction choiceTransaction;
    kernel::AlgorithmSemanticBuildReport choiceReport;
    if (!kernel::ResolveContextSemanticTransaction(incrementGuard, choice, subject,
            session.Catalog(), choiceTransaction, choiceReport)) return 18;
    const auto beforeMissing = session.World().Revision();
    auto selection = session.Runtime().ApplySemanticTransaction(choiceTransaction, incrementArguments, 0, incrementPolicy);
    if (selection.commit || session.World().Revision() != beforeMissing
        || session.Runtime().RngSnapshot().Find(stream) || selection.effects.sourceSpan.begin.source != 994) return 19;
    kernel::WorldTransaction seed;
    seed.commands.push_back(kernel::WorldCommand::CreateRngStream(stream, 91));
    if (!session.Runtime().ApplyImmediate(seed, 0)) return 20;
    const auto pick = [&](std::uint64_t initial, std::uint64_t total, std::uint64_t& consumed)
    {
        const auto minimum = (std::uint64_t{0} - total) % total;
        std::uint64_t draw = 0;
        consumed = 0;
        do { draw = kernel::DeterministicRngValue(91, initial + consumed); ++consumed; } while (draw < minimum);
        return draw % total;
    };
    std::uint64_t consumed = 0;
    const auto expected = pick(0, 50, consumed) < 20 ? "first" : "second";
    selection = session.Runtime().ApplySemanticTransaction(choiceTransaction, incrementArguments, 0, incrementPolicy);
    if (!selection.commit || session.Runtime().RngSnapshot().Find(stream)->drawCount != consumed
        || !check(settings, Value(Value::Object{{"retained", Value(true)}, {"choice", Value(expected)}}))) return 21;
    auto invalidChoice = choice;
    invalidChoice.weights = {0, 0, 0};
    if (kernel::ResolveContextSemanticTransaction(incrementGuard, invalidChoice, subject,
            session.Catalog(), choiceTransaction, choiceReport)) return 22;
    invalidChoice = choice;
    invalidChoice.weights = {std::numeric_limits<std::uint64_t>::max(), 1, 0};
    if (kernel::ResolveContextSemanticTransaction(incrementGuard, invalidChoice, subject,
            session.Catalog(), choiceTransaction, choiceReport)) return 22;
    invalidChoice = choice;
    invalidChoice.weights.pop_back();
    if (kernel::ResolveContextSemanticTransaction(incrementGuard, invalidChoice, subject,
            session.Catalog(), choiceTransaction, choiceReport)) return 22;
    auto nested = choice;
    nested.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
    kernel::AlgorithmSemanticEffectBlock outer;
    outer.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
    outer.selectionStream = stream;
    outer.weights = {1};
    outer.blocks.push_back(nested);
    if (!kernel::ResolveContextSemanticTransaction(incrementGuard, outer, subject,
            session.Catalog(), choiceTransaction, choiceReport)) return 23;
    const auto initialCount = session.Runtime().RngSnapshot().Find(stream)->drawCount;
    const auto nestedExpected = pick(initialCount + 1, 50, consumed) < 20 ? "first" : "second";
    selection = session.Runtime().ApplySemanticTransaction(choiceTransaction, incrementArguments, 0, incrementPolicy);
    if (!selection.commit || session.Runtime().RngSnapshot().Find(stream)->drawCount != initialCount + 1 + consumed
        || !check(settings, Value(Value::Object{{"retained", Value(true)}, {"choice", Value(nestedExpected)}}))) return 23;
    auto rollback = outer;
    kernel::AlgorithmSemanticEffect failure;
    failure.kind = kernel::AlgorithmSemanticEffectKind::SetComponentField;
    failure.component = settingsComponent;
    failure.fieldName = "settings";
    failure.operand.emplace();
    if (!ParseExpression("{ object_set = { object = " + settings + " key = \"\" value = yes } }", *failure.operand)) return 24;
    failure.operand->nodes[2].kind = kernel::AlgorithmSemanticExpressionKind::Field;
    failure.operand->nodes[2].fieldKind = kernel::AlgorithmSemanticFieldKind::Component;
    failure.operand->nodes[2].component = component;
    failure.operand->nodes[2].fieldName = "code";
    failure.operand->nodes[2].target = 0;
    rollback.blocks.front().blocks[0].effects.push_back(failure);
    rollback.blocks.front().blocks[1].effects.push_back(failure);
    if (!kernel::ResolveContextSemanticTransaction(incrementGuard, rollback, subject,
            session.Catalog(), choiceTransaction, choiceReport)) return 24;
    const auto beforeRollback = session.World().Revision();
    const auto savedCount = session.Runtime().RngSnapshot().Find(stream)->drawCount;
    selection = session.Runtime().ApplySemanticTransaction(choiceTransaction, incrementArguments, 0, incrementPolicy);
    if (selection.commit || session.World().Revision() != beforeRollback
        || session.Runtime().RngSnapshot().Find(stream)->drawCount != savedCount
        || !check(settings, Value(Value::Object{{"retained", Value(true)}, {"choice", Value(nestedExpected)}}))) return 24;
    if (!kernel::ResolveContextSemanticTransaction(incrementGuard, outer, subject,
            session.Catalog(), choiceTransaction, choiceReport)) return 25;
    auto tinyPolicy = incrementPolicy;
    tinyPolicy.instructionBudget = 1;
    selection = session.Runtime().ApplySemanticTransaction(choiceTransaction, incrementArguments, 0, tinyPolicy);
    if (selection.commit || session.Runtime().RngSnapshot().Find(stream)->drawCount != savedCount) return 25;
    if (!session.Runtime().ApplyImmediate(restore, 0)) return 25;
    kernel::WorldTransaction exhaustedStream;
    exhaustedStream.commands.push_back(kernel::WorldCommand::AdvanceRngStream(stream, savedCount,
        std::numeric_limits<std::uint64_t>::max() - savedCount));
    if (!session.Runtime().ApplyImmediate(exhaustedStream, 0)) return 26;
    const auto beforeExhaustion = session.World().Revision();
    selection = session.Runtime().ApplySemanticTransaction(choiceTransaction, incrementArguments, 0, incrementPolicy);
    if (selection.commit || session.World().Revision() != beforeExhaustion
        || session.Runtime().RngSnapshot().Find(stream)->drawCount != std::numeric_limits<std::uint64_t>::max()
        || !check(settings, Value(Value::Object{{"retained", Value(true)}}))) return 26;
    kernel::AlgorithmSemanticEffectBlock effects;
    effects.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
    for (const auto& key : {std::string("first"), dynamicKey})
    {
        kernel::AlgorithmSemanticEffect effect;
        effect.kind = kernel::AlgorithmSemanticEffectKind::SetComponentField;
        effect.component = kernel::StableComponentTypeId("sample.native_state.values");
        effect.fieldName = "settings";
        effect.operand.emplace();
        if (!ParseExpression("{ object_set = { object = " + settings + " key = " + key + " value = yes } }",
                *effect.operand)) return 10;
        effects.effects.push_back(std::move(effect));
    }
    kernel::AlgorithmSemanticPredicate guard;
    guard.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
    kernel::AlgorithmSemanticContextTransaction compiled;
    kernel::AlgorithmSemanticBuildReport report;
    if (!kernel::ResolveContextSemanticTransaction(guard, effects, subject, session.Catalog(), compiled, report)) return 10;
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{
        kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, entity.value, {}};
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 512;
    const auto revision = session.World().Revision();
    const auto rejected = session.Runtime().ApplySemanticTransaction(compiled, arguments, 0, policy);
    if (rejected.status != runtime::SemanticTransactionStatus::EffectsRejected
        || rejected.commit || !rejected.effects.commands.empty() || session.World().Revision() != revision
        || !check(settings, Value(Value::Object{{"retained", Value(true)}}))) return 11;
    std::cout << "Semantic Object probe: passed (editor settings and inventory bins)\n";
    return 0;
}
