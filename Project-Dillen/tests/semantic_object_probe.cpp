#include <iostream>
#include <limits>
#include <string>

#include "authoring_parser.hpp"
#include "algorithm_runtime.hpp"
#include "runtime_persistence.hpp"
#include "standalone_session.hpp"
#include "query_evaluator.hpp"
#include "execution_profile.hpp"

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

bool CheckIntegerSampling(host::StandaloneSession& session)
{
    using Value = kernel::MechanismValue;
    const auto type = kernel::StableEntityTypeId("sample.native_state.actor");
    const auto entity = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.native_state.first"));
    const auto stream = kernel::StableRngStreamId("sample.integer");
    kernel::AlgorithmSemanticQuerySubject subject;
    subject.referenceType = type.value;
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, entity.value, {}};
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 256;
    persistence::RuntimePersistenceService storage;
    const auto save = [&] {
        std::vector<std::uint8_t> bytes;
        if (!storage.Save(session.Runtime(), bytes)) bytes.clear();
        return bytes;
    };
    const auto baseline = save();
    const auto compile = [&](const std::string& sequence, kernel::AlgorithmSemanticContextTransaction& output) {
        kernel::AlgorithmSemanticEffectBlock block;
        kernel::AlgorithmSemanticPredicate guard;
        guard.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
        kernel::AlgorithmSemanticBuildReport report;
        return ParseBlock("{ scope = { root = subject name = actor } sequence = { " + sequence + " } }", block)
            && kernel::ResolveContextSemanticTransaction(guard, block, subject, session.Catalog(), output, report);
    };
    const std::string write = "set_component_field = { target = actor component = sample.native_state.values field = count value = { scope_value = roll } } ";
    const auto sample = [](const std::string& upper) { return "sample_integer = { stream = sample.integer upper = " + upper + " bind = roll } "; };
    const std::string setUpper = "set_component_field = { target = actor component = sample.native_state.values field = count value = 7 } ";
    const std::string dynamic = sample("{ field = { source = component component = sample.native_state.values name = count context = actor } }");
    kernel::AlgorithmSemanticContextTransaction compiled;
    if (baseline.empty() || !compile(sample("7") + write, compiled)
        || session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
        || save() != baseline) return false;
    const auto upper = std::uint64_t{4611686018427387905};
    const auto threshold = (std::uint64_t{0} - upper) % upper;
    std::uint64_t seed = 0;
    while (kernel::DeterministicRngValue(seed, 0) >= threshold && seed < 1000) ++seed;
    if (seed == 1000) return false;
    const auto create = "create_rng = { stream = sample.integer seed = " + std::to_string(seed) + " } ";
    const std::string reject = "effect_block = { scope = { root = current } require_trigger = yes trigger = { literal = no } "
        "effects = { set_component_field = { component = sample.native_state.values field = count value = 0 } } } ";
    if (!compile(create + sample("7") + write + reject, compiled)
        || session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
        || save() != baseline || session.Runtime().RngSnapshot().Find(stream)) return false;
    if (!compile(create + sample(std::to_string(upper)) + write, compiled)) return false;
    bool committed = false;
    for (std::uint32_t budgetSize = 1; budgetSize <= 128; ++budgetSize)
    {
        auto limited = policy;
        limited.instructionBudget = budgetSize;
        const auto result = session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), limited);
        if (result) { committed = true; break; }
        if (save() != baseline || (!result.precondition.budgetExceeded && result.effects.sourceSpan.begin.source != 994)) return false;
    }
    if (!committed) return false;
    const auto component = kernel::StableComponentTypeId("sample.native_state.values");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "count");
    const auto read = [&]() -> const Value* { return slot ? session.Runtime().Query().Components().FindField(entity, component, *slot) : nullptr; };
    std::uint64_t consumed = 0, draw = 0;
    do { draw = kernel::DeterministicRngValue(seed, consumed++); } while (draw < threshold);
    if (consumed <= 1 || !read() || *read() != Value(static_cast<std::int64_t>(draw % upper))
        || session.Runtime().RngSnapshot().Find(stream)->drawCount != consumed) return false;
    const auto beforeContinuation = save();
    if (!compile(setUpper + dynamic + write, compiled)
        || !session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)) return false;
    const auto continuation = save();
    if (!read() || std::get<std::int64_t>(read()->data) < 0 || std::get<std::int64_t>(read()->data) >= 7
        || !storage.Load(session.Runtime(), beforeContinuation)
        || !session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
        || save() != continuation) return false;
    for (const auto* upperText : {"0", "-1"})
        if (!compile(sample(upperText) + write, compiled)
            || session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
            || save() != continuation) return false;
    for (const auto& invalid : {sample("7.0") + write, sample("yes") + write,
            sample("7") + sample("7") + write,
            std::string("sample_integer = { stream = sample.integer upper = 7 bind = actor }"),
            "effect_block = { scope = { root = current } effects = { " + sample("7") + " } } " + write})
        if (compile(invalid, compiled)) return false;
    for (const bool stagedReads : {false, true})
    {
        kernel::AlgorithmSemanticEffectBlock block;
        if (!ParseBlock("{ scope = { root = component_owners type = sample.native_state.values name = actor } sequence = { "
                + sample("2147483649") + write + " } }", block)) return false;
        kernel::AlgorithmSemanticProgram raw, resolved;
        raw.readOwnWrites = stagedReads;
        kernel::AlgorithmSemanticStatement statement;
        statement.effectBlock = block;
        raw.stages[kernel::AlgorithmEntryPoint::Tick].push_back(statement);
        kernel::CompiledMechanismLayout layout;
        kernel::AlgorithmSemanticBuildReport report;
        if (!kernel::ResolveAlgorithmSemanticProgram(raw, layout, session.Catalog(), resolved, report)) return false;
        const auto execute = [&] {
            kernel::MechanismInstance instance;
            instance.lifecycle = kernel::MechanismLifecycleState::Active;
            auto lifecycle = instance.lifecycle;
            std::vector<Value> locals;
            std::vector<kernel::CapabilityBindingSlotId> capabilities;
            runtime::AlgorithmExecutionBudget budget(policy);
            runtime::AlgorithmInvocationContext invocation{runtime::AlgorithmRuntimeStage::Tick, session.World().Tick(),
                instance, session.Runtime().Query(), session.Runtime().Snapshot(), session.Runtime().RngSnapshot(),
                session.Catalog(), capabilities, nullptr, nullptr, nullptr, budget};
            return runtime::ExecuteSemanticAlgorithmStage(resolved, kernel::AlgorithmEntryPoint::Tick, invocation, locals, lifecycle);
        };
        const auto before = save();
        const auto beforeDraws = session.Runtime().RngSnapshot().Find(stream)->drawCount;
        const auto first = execute();
        if (!first || save() != before
            || !session.Runtime().ApplyImmediate(kernel::WorldTransaction{first.commands}, session.World().Tick())
            || session.Runtime().RngSnapshot().Find(stream)->drawCount <= beforeDraws) return false;
        const auto after = save();
        if (!storage.Load(session.Runtime(), before)) return false;
        const auto replay = execute();
        if (!replay || save() != before
            || !session.Runtime().ApplyImmediate(kernel::WorldTransaction{replay.commands}, session.World().Tick())
            || save() != after || !storage.Load(session.Runtime(), before)) return false;
    }
    if (!compile(sample("1") + write, compiled)
        || !session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
        || !read() || *read() != Value(std::int64_t{0})) return false;
    const auto count = session.Runtime().RngSnapshot().Find(stream)->drawCount;
    kernel::WorldTransaction exhaust;
    exhaust.commands.push_back(kernel::WorldCommand::AdvanceRngStream(stream, count, std::numeric_limits<std::uint64_t>::max() - count));
    if (!session.Runtime().ApplyImmediate(exhaust, session.World().Tick())) return false;
    const auto exhausted = save();
    if (session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
        || save() != exhausted || !storage.Load(session.Runtime(), baseline) || save() != baseline) return false;
    std::cout << "Integer sampling: expression bounds, rejection sampling, lexical binding, budget/late-failure rollback and reload continuation passed\n";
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
    {
        kernel::AlgorithmSemanticPredicate predicate;
        predicate.kind = kernel::AlgorithmSemanticPredicateKind::Compare;
        predicate.left.nodes.resize(7);
        auto& nodes = predicate.left.nodes;
        nodes[0].constant = Value(Value::Object{{"reserve", Value(std::int64_t{8})}});
        nodes[1].constant = Value("reserve");
        nodes[2].constant = Value(std::int64_t{9});
        nodes[3].kind = kernel::AlgorithmSemanticExpressionKind::ObjectSet;
        nodes[3].target = 0;
        nodes[3].left = 1;
        nodes[3].right = 2;
        nodes[4].kind = kernel::AlgorithmSemanticExpressionKind::ObjectGet;
        nodes[4].target = 3;
        nodes[4].left = 1;
        nodes[4].memberKind = kernel::MechanismValueKind::Integer;
        nodes[5] = nodes[4];
        nodes[5].target = 0;
        nodes[6].kind = kernel::AlgorithmSemanticExpressionKind::Binary;
        nodes[6].binaryOperator = kernel::AlgorithmBinaryOperator::Subtract;
        nodes[6].left = 4;
        nodes[6].right = 5;
        predicate.left.root = 6;
        predicate.right.nodes.emplace_back();
        predicate.right.nodes.front().constant = Value(std::int64_t{1});
        predicate.right.root = 0;
        kernel::AlgorithmSemanticQueryPredicate compiled;
        kernel::AlgorithmSemanticBuildReport report;
        if (!kernel::ResolveQuerySemanticPredicate(predicate, subject, session.Catalog(), compiled, report)
            || evaluate(compiled).outcome != kernel::AlgorithmSemanticPredicateOutcome::Match
            || evaluate(compiled, 1).outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault) return 69;
    }
    {
        kernel::AlgorithmSemanticPredicate predicate;
        predicate.kind = kernel::AlgorithmSemanticPredicateKind::Compare;
        predicate.left.nodes.resize(4);
        auto& nodes = predicate.left.nodes;
        nodes[0].constant = Value(Value::List{Value(std::int64_t{4})});
        nodes[1].constant = Value(std::int64_t{5});
        nodes[2].kind = kernel::AlgorithmSemanticExpressionKind::ListAppend;
        nodes[2].left = 0;
        nodes[2].right = 1;
        nodes[3].kind = kernel::AlgorithmSemanticExpressionKind::List;
        nodes[3].elements = {2, 0, 2};
        predicate.left.root = 3;
        predicate.right.nodes.emplace_back();
        const Value appended(Value::List{Value(std::int64_t{4}), Value(std::int64_t{5})});
        predicate.right.nodes.front().constant = Value(Value::List{appended, nodes[0].constant, appended});
        predicate.right.root = 0;
        kernel::AlgorithmSemanticQueryPredicate compiled;
        kernel::AlgorithmSemanticBuildReport report;
        if (!kernel::ResolveQuerySemanticPredicate(predicate, subject, session.Catalog(), compiled, report)
            || evaluate(compiled).outcome != kernel::AlgorithmSemanticPredicateOutcome::Match
            || evaluate(compiled, 2).outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault) return 74;
    }
    {
        kernel::AlgorithmSemanticPredicate predicate;
        predicate.kind = kernel::AlgorithmSemanticPredicateKind::Compare;
        predicate.left.nodes.emplace_back();
        Value::List expected;
        predicate.left.nodes.front().constant = Value(expected);
        for (std::int64_t index = 1; index <= 32; ++index)
        {
            const auto previous = static_cast<kernel::AlgorithmSemanticExpressionNodeId>(predicate.left.nodes.size() - 1);
            kernel::AlgorithmSemanticExpressionNode value;
            value.constant = Value(index);
            predicate.left.nodes.push_back(std::move(value));
            kernel::AlgorithmSemanticExpressionNode append;
            append.kind = kernel::AlgorithmSemanticExpressionKind::ListAppend;
            append.left = previous;
            append.right = previous + 1;
            predicate.left.nodes.push_back(std::move(append));
            expected.emplace_back(index);
        }
        const auto tail = static_cast<kernel::AlgorithmSemanticExpressionNodeId>(predicate.left.nodes.size() - 1);
        kernel::AlgorithmSemanticExpressionNode root;
        root.kind = kernel::AlgorithmSemanticExpressionKind::List;
        root.elements = {tail, tail};
        predicate.left.nodes.push_back(std::move(root));
        predicate.left.root = tail + 1;
        predicate.right.nodes.emplace_back();
        predicate.right.nodes.front().constant = Value(Value::List{Value(expected), Value(expected)});
        predicate.right.root = 0;
        kernel::AlgorithmSemanticQueryPredicate compiled;
        kernel::AlgorithmSemanticBuildReport report;
        if (!kernel::ResolveQuerySemanticPredicate(predicate, subject, session.Catalog(), compiled, report)
            || evaluate(compiled, 2048).outcome != kernel::AlgorithmSemanticPredicateOutcome::Match
            || evaluate(compiled, 1).outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault) return 79;
    }
    const std::string collection = "scope = { root = collection name = entry collection = { integer_range = { begin = 1 end = 4 } } } ";
    const std::string member = "{ object_get = { object = { scope_value = entry } key = value value_kind = integer } }";
    const auto aggregate = [&](const std::string& reducer) { return "{ aggregate = { " + collection + "reduce = " + reducer
        + (reducer == "count" ? "" : " value = " + member) + " } }"; };
    if (!check("{ floor = 2.99 }", Value(std::int64_t{2}))
        || !check("{ floor = 2.99999 }", Value(std::int64_t{2}))
        || !check("{ floor = -0.00001 }", Value(std::int64_t{-1}))
        || !check("{ floor = -2.01 }", Value(std::int64_t{-3}))
        || !check("{ floor = -2.0 }", Value(std::int64_t{-2}))
        || !check("{ floor = -0.01 }", Value(std::int64_t{-1}))
        || !check(aggregate("sum"), Value(std::int64_t{6}))
        || !check(aggregate("min"), Value(std::int64_t{1}))
        || !check(aggregate("max"), Value(std::int64_t{3}))
        || !check(aggregate("count"), Value(std::int64_t{3}))) return 60;
    kernel::QueryBindingDefinition expressionBinding;
    expressionBinding.terminal = kernel::QueryTerminalKind::Expression;
    expressionBinding.missing = kernel::QueryMissingPolicy::Fault;
    const auto queryExpression = [&](const std::string& text, std::uint32_t limit = 512) {
        expressionBinding.expression.emplace();
        runtime::QueryEvaluationResult failure;
        failure.status = runtime::QueryEvaluationStatus::Fault;
        kernel::CompiledQueryBinding compiled;
        std::string message;
        if (!ParseExpression(text, *expressionBinding.expression)
            || !kernel::CompileQueryBinding(expressionBinding, session.Catalog(), compiled, message)) return failure;
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = limit;
        runtime::AlgorithmExecutionBudget budget(policy);
        return runtime::EvaluateQueryBinding(compiled, session.Runtime().Query(), session.Catalog(),
            {kernel::QuerySubjectKind::Entity, entity.value}, budget);
    };
    const auto querySum = queryExpression(aggregate("sum"));
    const std::string firstStep = "{ seeded_step = { seed = 42 index = 0 spread = 1.0 round_scale = 1000 } }";
    const auto firstSample = queryExpression(firstStep, 2048);
    const auto lastSample = queryExpression("{ seeded_step = { seed = 42 index = 624 spread = 1.0 round_scale = 1000 } }", 2048);
    const auto truncated = queryExpression("{ seeded_step = { seed = 42 index = 0 spread = 1.0 trunc_scale = 99 } }", 2048);
    if (!firstSample || firstSample.items.size() != 1 || firstSample.items.front().value != Value(std::int64_t{-433})
        || !lastSample || lastSample.items.size() != 1 || lastSample.items.front().value != Value(std::int64_t{193})
        || !truncated || truncated.items.size() != 1 || truncated.items.front().value != Value(std::int64_t{-42})
        || queryExpression(firstStep, 100).status != runtime::QueryEvaluationStatus::BudgetExceeded
        || queryExpression("{ seeded_step = { seed = 42 index = -1 spread = 1.0 round_scale = 1 } }", 2048).status
            != runtime::QueryEvaluationStatus::Fault) return 86;
    const auto maximum = queryExpression("{ floor = 922337203685477 }");
    if (!querySum || querySum.items.size() != 1 || querySum.items.front().value != Value(std::int64_t{6})
        || !maximum || maximum.items.front().value != Value(std::int64_t{922337203685477})
        || queryExpression(aggregate("sum"), 2).status != runtime::QueryEvaluationStatus::BudgetExceeded
        || queryExpression(aggregate("require_one")).status != runtime::QueryEvaluationStatus::Fault
        || queryExpression("{ floor = yes }").status != runtime::QueryEvaluationStatus::Fault) return 61;
    const std::string emptyScope = "scope = { root = collection name = entry collection = { integer_range = { begin = 0 end = 0 } } } ";
    if (!check("{ aggregate = { " + emptyScope + "reduce = sum value = 1.0 } }", Value(0.0))
        || !check("{ aggregate = { " + emptyScope + "reduce = count } }", Value(std::int64_t{0}))
        || queryExpression("{ aggregate = { " + emptyScope + "reduce = min value = 1.0 } }").status
            != runtime::QueryEvaluationStatus::Empty) return 62;
    const std::string missingValue = "{ object_get = { object = { constant = { object = { retained = yes } } } key = absent value_kind = decimal } }";
    if (!check("{ aggregate = { " + collection + "reduce = sum missing = skip value = " + missingValue + " } }", Value(0.0))
        || queryExpression("{ aggregate = { " + collection + "reduce = sum value = " + missingValue + " } }").status
            != runtime::QueryEvaluationStatus::Fault
        || queryExpression("{ aggregate = { " + collection + "reduce = sum missing = skip value = yes } }").status
            != runtime::QueryEvaluationStatus::Fault) return 63;
    const std::string inner = "{ aggregate = { scope = { root = collection name = inner collection = { integer_range = { begin = 10 end = 12 } } } "
        "reduce = sum value = { binary = { left = " + member + " op = add right = { object_get = { object = { scope_value = inner } key = value value_kind = integer } } } } } }";
    if (!check("{ aggregate = { " + collection + "reduce = sum value = " + inner + " } }", Value(std::int64_t{75}))) return 64;
    {
        const auto standalone = [&](const std::string& sourceText) {
            kernel::AlgorithmSemanticExpression expression;
            kernel::AlgorithmSemanticQueryExpression resolved;
            kernel::AlgorithmSemanticBuildReport report;
            if (!ParseExpression(sourceText, expression)
                || !kernel::ResolveQuerySemanticExpression(expression, subject, session.Catalog(), resolved, report))
                return runtime::SemanticExpressionResult{};
            kernel::AlgorithmExecutionPolicy policy;
            runtime::AlgorithmExecutionBudget budget(policy);
            runtime::SemanticQueryContext context{session.Runtime().Query(), session.Runtime().Snapshot(), session.Catalog(), budget};
            context.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, entity.value, {}};
            return runtime::EvaluateSemanticExpression(resolved, context);
        };
        const auto largest = standalone("{ floor = 9223372036854775807 }");
        const auto smallest = standalone("{ floor = -9223372036854775808.0 }");
        if (largest.status != runtime::SemanticExpressionStatus::Ok || largest.value != Value(std::numeric_limits<std::int64_t>::max())
            || smallest.status != runtime::SemanticExpressionStatus::Ok || smallest.value != Value(std::numeric_limits<std::int64_t>::min())
            || standalone("{ floor = 9223372036854775808.0 }").status != runtime::SemanticExpressionStatus::Fault) return 65;
        persistence::RuntimePersistenceService persistence;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            if (!persistence.Save(session.Runtime(), bytes)) bytes.clear();
            return bytes;
        };
        const auto baseline = save();
        const auto compile = [&](const std::string& after, kernel::AlgorithmSemanticContextTransaction& compiled) {
            kernel::AlgorithmSemanticEffectBlock block;
            kernel::AlgorithmSemanticPredicate guard;
            guard.kind = kernel::AlgorithmSemanticPredicateKind::Literal;
            kernel::AlgorithmSemanticBuildReport report;
            return ParseBlock("{ scope = { root = subject name = actor } sequence = { "
                "set_component_field = { component = sample.native_state.values field = count value = 7 } "
                "set_component_field = { component = sample.native_state.values field = count value = { aggregate = { " + collection
                + "reduce = sum value = { field = { source = component component = sample.native_state.values name = count context = actor } } } } } "
                + after + " } }", block)
                && kernel::ResolveContextSemanticTransaction(guard, block, subject, session.Catalog(), compiled, report);
        };
        kernel::AlgorithmSemanticContextTransaction compiled;
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, entity.value, {}};
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 512;
        if (baseline.empty() || !compile("", compiled)
            || !session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
            || !check("{ field = { source = component component = sample.native_state.values name = count } }", Value(std::int64_t{21}))
            || !persistence.Load(session.Runtime(), baseline)) return 66;
        if (!compile("effect_block = { scope = { root = current } require_trigger = yes trigger = { literal = no } "
                "effects = { set_component_field = { component = sample.native_state.values field = count value = 0 } } }", compiled)
            || session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
            || save() != baseline) return 67;
    }
    std::cout << "Floor and aggregation: typed reductions, nested lexical frames, missing/empty/fault and shared Query budget passed\n";
    const std::string settings = "{ field = { source = component component = sample.native_state.values name = settings } }";
    if (!check("{ integer_range = { begin = -2 end = 1 } }",
            Value(Value::List{Value(std::int64_t{-2}), Value(std::int64_t{-1}), Value(std::int64_t{0})}))
        || !check("{ integer_range = { begin = 7 end = 7 } }", Value(Value::List{}))) return 37;
    kernel::AlgorithmSemanticQueryPredicate range;
    if (resolve("{ integer_range = { begin = 0.0 end = 3 } }", Value(Value::List{}), range)
        || !resolve("{ integer_range = { begin = 2 end = 1 } }", Value(Value::List{}), range)
        || evaluate(range).outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault
        || !resolve("{ integer_range = { begin = -9223372036854775808 end = 9223372036854775807 } }", Value(Value::List{}), range)
        || evaluate(range, 16).outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault) return 38;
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
    const auto entityReference = Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity, type.value, entity.value});
    const std::string referenceObject = "{ object = { field = { name = actor value = { scope_value = current } } } }";
    const std::string referenceRead = "{ object_get = { object = " + referenceObject
        + " key = actor value_kind = reference reference_kind = entity reference_type = sample.native_state.actor } }";
    if (!check(referenceRead, entityReference)
        || !check("{ object_get = { object = " + referenceObject
            + " key = absent value_kind = reference reference_kind = entity reference_type = sample.native_state.actor default = { scope_value = current } } }", entityReference)) return 50;
    const auto wrongReference = Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
        kernel::StableEntityTypeId("sample.other").value, entity.value});
    if (!resolve("{ object_get = { object = " + referenceObject
            + " key = actor value_kind = reference reference_kind = entity reference_type = sample.other } }", wrongReference, read)
        || evaluate(read).outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault
        || resolve("{ object_get = { object = " + referenceObject
            + " key = absent value_kind = reference reference_kind = entity reference_type = sample.other default = { scope_value = current } } }", wrongReference, read)) return 51;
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
    if (!check("{ list_append = { list = { constant = { list = { 2 2 } } } value = 1 } }",
            Value(Value::List{Value(std::int64_t{2}), Value(std::int64_t{2}), Value(std::int64_t{1})}))
        || !check("{ sqrt = 9.0 }", Value(3.0))
        || !check("{ sqrt = 2.0 }", Value(1.41))
        || !check("{ sqrt = 0.0 }", Value(0.0))) return 27;
    kernel::AlgorithmSemanticQueryPredicate squareRoot;
    if (!resolve("{ sqrt = -1.0 }", Value(0.0), squareRoot)
        || evaluate(squareRoot).outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault) return 27;
    const auto runCollection = [&](const std::string& input, bool requiredFailure) {
        const auto inputExpression = input.find("integer_range") != std::string::npos ? input : "{ constant = " + input + " }";
        const std::string ownerSettings =
            "{ field = { source = component component = sample.native_state.values name = settings context = owner } }";
        const std::string body =
            "{ scope = { root = subject name = owner } sequence = { "
            "set_component_field = { component = sample.native_state.values field = settings value = { object = { "
            "field = { name = input value = " + inputExpression + " } field = { name = output value = { list = {} } } } } } "
            "effect_block = { scope = { root = collection name = entry collection = { object_get = { object = "
            + ownerSettings + " key = input value_kind = " + (input.find("object") != std::string::npos ? "object" : "list") + " } } } sequence = { "
            "effect_block = { scope = { root = current } effects = { "
            "set_component_field = { target = owner component = sample.native_state.values field = settings value = "
            "{ object_set = { object = " + ownerSettings + " key = output value = { list_append = { "
            "list = { object_get = { object = " + ownerSettings + " key = output value_kind = list } } "
            "value = { scope_value = entry } } } } } } } } "
            "set_component_field = { target = owner component = sample.native_state.values field = settings value = "
            "{ object_set = { object = " + ownerSettings + " key = input value = { list = {} } } } } } } "
            + (requiredFailure ? std::string("effect_block = { scope = { root = current } require_trigger = yes "
                "trigger = { compare = { left = 1 op = eq right = 2 } } effects = { "
                "set_component_field = { component = sample.native_state.values field = settings value = { object = {} } } } } ") : "")
            + "} }";
        kernel::AlgorithmSemanticEffectBlock collection;
        kernel::AlgorithmSemanticContextTransaction execution;
        kernel::AlgorithmSemanticBuildReport diagnostics;
        if (!ParseBlock(body, collection)
            || !kernel::ResolveContextSemanticTransaction(guard, collection, subject, session.Catalog(), execution, diagnostics)) return false;
        const auto before = session.World().Revision();
        policy.instructionBudget = 2048;
        const auto outcome = session.Runtime().ApplySemanticTransaction(execution, arguments, 0, policy);
        return requiredFailure ? !outcome.commit && session.World().Revision() == before : static_cast<bool>(outcome);
    };
    if (!runCollection("{ list = { 2 2 1 } }", false)
        || !check("{ object_get = { object = " + settings + " key = output value_kind = list } }",
            Value(Value::List{
                Value(Value::Object{{"key", Value(std::int64_t{0})}, {"value", Value(std::int64_t{2})}}),
                Value(Value::Object{{"key", Value(std::int64_t{1})}, {"value", Value(std::int64_t{2})}}),
                Value(Value::Object{{"key", Value(std::int64_t{2})}, {"value", Value(std::int64_t{1})}})}))) return 28;
    if (!runCollection("{ object = { zebra = 2 alpha = 1 } }", false)
        || !check("{ object_get = { object = " + settings + " key = output value_kind = list } }",
            Value(Value::List{
                Value(Value::Object{{"key", Value("alpha")}, {"value", Value(std::int64_t{1})}}),
                Value(Value::Object{{"key", Value("zebra")}, {"value", Value(std::int64_t{2})}})}))) return 29;
    if (!runCollection("{ list = {} }", false)
        || !runCollection("{ list = { 1 2 } }", true)
        || !runCollection("{ integer_range = { begin = 0 end = 3 } }", false)
        || !runCollection("{ integer_range = { begin = 0 end = 1000000000 } }", true)) return 30;
    kernel::AlgorithmSemanticEffectBlock accumulated;
    const std::string increment = "set_component_field = { component = sample.native_state.values field = count "
        "value = { binary = { left = { field = { source = component component = sample.native_state.values name = count } } "
        "op = add right = 1 } } } ";
    if (!ParseBlock("{ scope = { root = component_owners type = sample.native_state.values } sequence = { "
            + increment + increment + "} }", accumulated)) return 31;
    kernel::AlgorithmSemanticProgram rawProgram, resolvedProgram;
    rawProgram.readOwnWrites = true;
    kernel::AlgorithmSemanticStatement stage;
    stage.effectBlock = accumulated;
    rawProgram.stages[kernel::AlgorithmEntryPoint::Tick].push_back(stage);
    kernel::CompiledMechanismLayout emptyLayout;
    if (!kernel::ResolveAlgorithmSemanticProgram(rawProgram, emptyLayout, session.Catalog(), resolvedProgram, report)) return 31;
    const auto countSlot = session.Catalog().ResolveComponentFieldSlot(settingsComponent, 1, "count");
    if (!countSlot) return 31;
    const auto oldCount = *session.Runtime().Query().Components().FindField(entity, settingsComponent, *countSlot);
    const auto beforeStage = session.World().Revision();
    kernel::MechanismInstance isolatedInvocation;
    isolatedInvocation.lifecycle = kernel::MechanismLifecycleState::Active;
    std::vector<Value> localValues;
    auto lifecycle = isolatedInvocation.lifecycle;
    policy.instructionBudget = 4096;
    runtime::AlgorithmExecutionBudget stageBudget(policy);
    std::vector<kernel::CapabilityBindingSlotId> capabilities;
    runtime::AlgorithmInvocationContext invocation{runtime::AlgorithmRuntimeStage::Tick, session.World().Tick(),
        isolatedInvocation, session.Runtime().Query(), session.Runtime().Snapshot(), session.Runtime().RngSnapshot(),
        session.Catalog(), capabilities, nullptr, nullptr, nullptr, stageBudget};
    const auto staged = runtime::ExecuteSemanticAlgorithmStage(resolvedProgram, kernel::AlgorithmEntryPoint::Tick,
        invocation, localValues, lifecycle);
    if (!staged || session.World().Revision() != beforeStage
        || *session.Runtime().Query().Components().FindField(entity, settingsComponent, *countSlot) != oldCount) return 31;
    if (!session.Runtime().ApplyImmediate(kernel::WorldTransaction{staged.commands}, session.World().Tick())
        || *session.Runtime().Query().Components().FindField(entity, settingsComponent, *countSlot)
            != Value(std::get<std::int64_t>(oldCount.data) + 2)) return 31;
    std::vector<kernel::AlgorithmSemanticScope> scopes;
    for (const auto& input : {"{ list = { 1 2 } }", "{ list = { 9 9 } }"})
    {
        kernel::AlgorithmSemanticScope scope;
        scope.root = kernel::AlgorithmSemanticScopeRootKind::Collection;
        scope.collection.emplace();
        if (!ParseExpression(std::string("{ constant = ") + input + " }", *scope.collection)) return 32;
        scopes.push_back(std::move(scope));
    }
    std::vector<kernel::AlgorithmSemanticScope> resolvedScopes;
    std::uint32_t slots = 0;
    if (!kernel::ResolveQuerySemanticScopes(scopes, subject, session.Catalog(), resolvedScopes, slots, report)) return 32;
    runtime::AlgorithmExecutionBudget queryBudget(policy);
    runtime::SemanticQueryContext queryContext{session.Runtime().Query(), session.Runtime().Snapshot(), session.Catalog(), queryBudget};
    const auto selected = runtime::EvaluateSemanticScopes(resolvedScopes, slots, queryContext);
    if (selected.values.size() != 4 || selected.values[0].id != 0 || selected.values[1].id != 1
        || selected.values[2].id != 0 || selected.values[3].id != 1) return 32;
    const std::string instantiate = "instantiate_entity = { entity_type = sample.native_state.actor "
        "definition = sample.native_state.first ordinal = 17 bind = created } ";
    const std::string setCreated = "effect_block = { scope = { root = named context = created } effects = { "
        "set_component_field = { component = sample.native_state.values field = count value = 71 } } } ";
    kernel::AlgorithmSemanticEffectBlock creation;
    if (!ParseBlock("{ scope = { root = subject name = caller } sequence = { " + instantiate + setCreated + "} }", creation)
        || !kernel::ResolveContextSemanticTransaction(guard, creation, subject, session.Catalog(), compiled, report)) return 33;
    const auto createdId = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.native_state.first"), 17);
    const auto beforeCreate = session.World().Entities().Size();
    const auto created = session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy);
    if (!created || session.World().Entities().Size() != beforeCreate + 1
        || !session.World().Entities().Find(createdId)
        || *session.Runtime().Query().Components().FindField(createdId, settingsComponent, *countSlot)
            != Value(std::int64_t{71})) return 33;
    const auto afterCreate = session.World().Revision();
    if (session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
        || session.World().Revision() != afterCreate) return 34;
    if (!ParseBlock("{ scope = { root = subject } sequence = { " + setCreated + instantiate + "} }", creation)
        || kernel::ResolveContextSemanticTransaction(guard, creation, subject, session.Catalog(), compiled, report)) return 35;
    if (!ParseBlock("{ scope = { root = subject } sequence = { "
            "effect_block = { scope = { root = current } effects = { " + instantiate + "} } " + setCreated + "} }", creation)
        || kernel::ResolveContextSemanticTransaction(guard, creation, subject, session.Catalog(), compiled, report)) return 35;
    const auto instantiateNext = std::string("instantiate_entity = { entity_type = sample.native_state.actor ")
        + "definition = sample.native_state.first ordinal = 18 bind = created } ";
    if (!ParseBlock("{ scope = { root = subject } sequence = { " + instantiateNext + setCreated
            + "effect_block = { scope = { root = current } require_trigger = yes trigger = { literal = no } effects = { "
            "set_component_field = { component = sample.native_state.values field = count value = 0 } } } } }", creation)
        || !kernel::ResolveContextSemanticTransaction(guard, creation, subject, session.Catalog(), compiled, report)) return 36;
    if (session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
        || session.World().Revision() != afterCreate || session.World().Entities().Size() != beforeCreate + 1) return 36;
    const auto graphText = [](std::int64_t first, std::int64_t second, bool failing)
    {
        return "{ scope = { root = subject } sequence = { instantiate_graph = { nodes = { "
            "node = { entity_type = sample.native_state.actor definition = sample.native_state.first ordinal = "
            + std::to_string(first) + " bind = parent } "
            "node = { entity_type = sample.native_state.actor definition = sample.native_state.first ordinal = "
            + std::to_string(second) + " bind = child } } body = { scope = { root = current } sequence = { "
            "set_component_field = { target = child component = sample.native_state.values field = settings "
            "value = { object = { field = { name = parent value = { scope_value = parent } } } } } "
            + (failing ? "effect_block = { scope = { root = current } require_trigger = yes trigger = { literal = no } "
                "effects = { set_component_field = { component = sample.native_state.values field = count value = 0 } } } " : "")
            + "} } } } }";
    };
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> beforeGraph, savedGraph, loadedGraph;
    if (!persistence.Save(session.Runtime(), beforeGraph)
        || !ParseBlock(graphText(40, 41, false), creation)
        || !kernel::ResolveContextSemanticTransaction(guard, creation, subject, session.Catalog(), compiled, report)
        || !session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
        || !persistence.Save(session.Runtime(), savedGraph)) return 39;
    const auto graphChild = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.native_state.first"), 41);
    const auto graphParent = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.native_state.first"), 40);
    const auto* childSettings = session.Runtime().Query().Components().FindField(graphChild, settingsComponent, *settingsSlot);
    const Value expectedGraph(Value::Object{{"parent", Value(kernel::MechanismReference{
        kernel::MechanismReferenceKind::Entity, type.value, graphParent.value})}});
    if (!childSettings || *childSettings != expectedGraph
        || !persistence.Load(session.Runtime(), savedGraph) || !persistence.Save(session.Runtime(), loadedGraph)
        || loadedGraph != savedGraph) return 40;
    for (const auto& source : {graphText(42, 43, true), graphText(42, 41, false)})
    {
        if (!ParseBlock(source, creation)
            || !kernel::ResolveContextSemanticTransaction(guard, creation, subject, session.Catalog(), compiled, report)
            || session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
            || !persistence.Save(session.Runtime(), loadedGraph) || loadedGraph != savedGraph) return 41;
    }
    if (!persistence.Load(session.Runtime(), beforeGraph)
        || !ParseBlock(graphText(40, 41, false), creation)
        || !kernel::ResolveContextSemanticTransaction(guard, creation, subject, session.Catalog(), compiled, report)
        || !session.Runtime().ApplySemanticTransaction(compiled, arguments, session.World().Tick(), policy)
        || !persistence.Save(session.Runtime(), loadedGraph) || loadedGraph != savedGraph) return 42;
    if (!CheckIntegerSampling(session)) return 43;
    kernel::WorldTransaction clearOptional;
    clearOptional.commands.push_back(kernel::WorldCommand::SetComponentField(entity, settingsComponent, *countSlot, Value{}));
    if (!session.Runtime().ApplyImmediate(clearOptional, session.World().Tick())
        || !resolve("{ field = { source = component component = sample.native_state.values name = count } }", Value(std::int64_t{0}), read)
        || evaluate(read).outcome != kernel::AlgorithmSemanticPredicateOutcome::Missing
        || !persistence.Save(session.Runtime(), loadedGraph) || !persistence.Load(session.Runtime(), loadedGraph)
        || !persistence.Save(session.Runtime(), savedGraph) || savedGraph != loadedGraph) return 53;
    kernel::MechanismFieldSchema required;
    required.kind = kernel::MechanismValueKind::String;
    required.required = true;
    if (kernel::MechanismValueMatchesSchema(required, Value{})) return 54;
    std::vector<std::uint8_t> retainedSave;
    for (const auto retention : {runtime::WorldEventRetention::Retained,
                                 runtime::WorldEventRetention::DispatchOnly})
    {
        auto candidate = session.World();
        runtime::KernelRuntime observer(candidate, session.Catalog(), retention);
        kernel::WorldTransaction observerTransaction;
        observerTransaction.commands.push_back(kernel::WorldCommand::SetComponentField(
            entity, settingsComponent, *countSlot, Value(std::int64_t{99})));
        if (!observer.ApplyImmediate(observerTransaction, candidate.Tick())
            || !observer.ApplyImmediate(observerTransaction, candidate.Tick())) return 70;
        observerTransaction.commands.front() = kernel::WorldCommand::SetComponentField(
            entity, settingsComponent, kernel::ComponentFieldSlotId{}, Value(std::int64_t{1}));
        if (observer.ApplyImmediate(observerTransaction, candidate.Tick())) return 71;
        std::vector<std::uint8_t> saved;
        if (!persistence.Save(observer, saved)) return 72;
        if (retention == runtime::WorldEventRetention::Retained) retainedSave = saved;
        else if (!observer.Events().Empty() || observer.PendingAlgorithmEventCount() != 0
            || saved != retainedSave) return 73;
    }
    {
        kernel::AlgorithmSemanticEffectBlock block;
        kernel::AlgorithmSemanticContextTransaction profiled;
        if (!ParseBlock("{ scope = { root = subject } sequence = { "
                "set_component_field = { component = sample.native_state.values field = count value = 81 } "
                "set_component_field = { component = sample.native_state.values field = count value = 82 } } }", block)
            || !kernel::ResolveContextSemanticTransaction(guard, block, subject, session.Catalog(), profiled, report)) return 75;
        std::vector<std::uint8_t> plain;
        std::vector<runtime::ExecutionProfileRecord> records;
        for (const bool enabled : {false, true})
        {
            auto candidate = session.World();
            runtime::KernelRuntime observer(candidate, session.Catalog());
            runtime::ExecutionProfileSink sink;
            if (enabled) sink = [&](const auto& record) { records.push_back(record); };
            runtime::ExecutionProfileSession tracing(std::move(sink));
            const auto applied = observer.ApplySemanticTransaction(profiled, arguments, candidate.Tick(), policy);
            std::vector<std::uint8_t> saved;
            if (!applied || !applied.commit || applied.commit->changes.size() != 2
                || applied.effects.commands.size() != 2 || !persistence.Save(observer, saved)) return 76;
            if (!enabled) plain = std::move(saved);
            else if (saved != plain) return 77;
        }
        bool sawStagedFlush = false, sawFinalCommit = false;
        for (const auto& record : records)
        {
            if (record.begin) continue;
            if (std::string(record.stage) == "staged_flush")
                sawStagedFlush = record.commands == 2 && record.changes == 0 && record.payloadValues == 2 && record.parent != 0;
            if (std::string(record.stage) == "final_commit")
                sawFinalCommit = record.commands == 2 && record.changes == 2 && record.payloadValues == 2;
        }
        if (!sawStagedFlush || !sawFinalCommit || runtime::executionProfileSink != nullptr) return 78;
    }
    std::cout << "Semantic Object probe: passed (typed References, optional Missing/reload, collections, bounded Integer ranges, integer sampling, atomic graph instances, rollback and reload)\n";
    return 0;
}
