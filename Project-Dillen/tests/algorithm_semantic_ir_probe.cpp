#include <cstdint>
#include <iostream>

#include "algorithm_semantic_ir.hpp"

namespace {

using namespace dillen::kernel;

AlgorithmSourceSpan KnownSpan(std::uint32_t line)
{
    AlgorithmSourceSpan span;
    span.begin.offset = line * 10;
    span.begin.line = line;
    span.begin.column = 3;
    span.end.offset = line * 10 + 5;
    span.end.line = line;
    span.end.column = 8;
    return span;
}

AlgorithmInstructionDefinition MakeEffect()
{
    AlgorithmInstructionDefinition effect;
    effect.kind = AlgorithmInstructionKind::SetFieldComputed;
    effect.field = "result";
    effect.left.root = AlgorithmReadRoot::SelfField;
    effect.left.selfField = "input";
    effect.hasRight = true;
    effect.right.root = AlgorithmReadRoot::Constant;
    effect.right.constant = MechanismValue(std::int64_t{2});
    effect.binaryOperator = AlgorithmBinaryOperator::Multiply;
    effect.sourceSpan = KnownSpan(8);

    AlgorithmConditionDefinition condition;
    condition.kind = AlgorithmConditionKind::SelfFieldEquals;
    condition.field = "enabled";
    condition.value = MechanismValue(true);
    condition.sourceSpan = KnownSpan(9);
    effect.conditions.push_back(std::move(condition));
    return effect;
}

AlgorithmDescriptor MakeDeclarative()
{
    AlgorithmDescriptor descriptor;
    descriptor.id = StableAlgorithmId("dillen.test.semantic_declarative");
    descriptor.canonicalName = "dillen.test.semantic_declarative";
    descriptor.version = 1;
    descriptor.backend = AlgorithmBackend::Declarative;
    descriptor.entryPoints = AlgorithmEntryPoint::Tick;
    descriptor.source.sourceName = "semantic_probe";
    descriptor.source.virtualPath = "algorithms/declarative.dalgorithm";
    descriptor.source.declarationSpan = KnownSpan(1);
    descriptor.program.stages[AlgorithmEntryPoint::Tick].push_back(
        MakeEffect()
    );
    return descriptor;
}

AlgorithmDescriptor MakeScript()
{
    AlgorithmDescriptor descriptor;
    descriptor.id = StableAlgorithmId("dillen.test.semantic_script");
    descriptor.canonicalName = "dillen.test.semantic_script";
    descriptor.version = 1;
    descriptor.backend = AlgorithmBackend::Script;
    descriptor.entryPoints = AlgorithmEntryPoint::Tick;
    descriptor.source.sourceName = "semantic_probe";
    descriptor.source.virtualPath = "algorithms/script.dalgorithm";
    descriptor.source.declarationSpan = KnownSpan(2);

    ControlledScriptInstructionDefinition transact;
    transact.kind = ControlledScriptInstructionKind::Transact;
    transact.action = MakeEffect();
    transact.sourceSpan = KnownSpan(10);
    descriptor.script.stages[AlgorithmEntryPoint::Tick].push_back(
        std::move(transact)
    );
    ControlledScriptInstructionDefinition halt;
    halt.kind = ControlledScriptInstructionKind::Halt;
    halt.sourceSpan = KnownSpan(11);
    descriptor.script.stages[AlgorithmEntryPoint::Tick].push_back(
        std::move(halt)
    );
    return descriptor;
}

bool CheckEffect(const AlgorithmSemanticEffectBlock& block)
{
    if (block.scope.root != AlgorithmSemanticScopeRootKind::Invocation
        || block.effects.size() != 1
        || !block.trigger
        || block.trigger->kind != AlgorithmSemanticPredicateKind::Compare
        || block.trigger->compatibilityEncoding
            != AlgorithmConditionKind::SelfFieldEquals)
    {
        return false;
    }
    const AlgorithmSemanticEffect& effect = block.effects.front();
    if (!effect.sourceSpan.IsKnown()
        || !effect.operand
        || effect.operand->nodes.size() != 3
        || effect.operand->root != 2
        || effect.operand->nodes[2].kind
            != AlgorithmSemanticExpressionKind::Binary
        || effect.operand->nodes[2].type.typeClass
            != AlgorithmSemanticTypeClass::Numeric)
    {
        return false;
    }
    AlgorithmInstructionDefinition restored;
    return MaterializeAlgorithmEffectBlock(block, restored)
        && restored.kind == AlgorithmInstructionKind::SetFieldComputed
        && restored.field == "result"
        && restored.left.root == AlgorithmReadRoot::SelfField
        && restored.left.selfField == "input"
        && restored.hasRight
        && restored.right.root == AlgorithmReadRoot::Constant
        && restored.right.constant
            == MechanismValue(std::int64_t{2})
        && restored.binaryOperator == AlgorithmBinaryOperator::Multiply
        && restored.conditions.size() == 1
        && restored.conditions.front().kind
            == AlgorithmConditionKind::SelfFieldEquals
        && restored.conditions.front().field == "enabled"
        && restored.conditions.front().value == MechanismValue(true)
        && restored.conditions.front().sourceSpan.IsKnown();
}

}

int main()
{
    using namespace dillen::kernel;

    AlgorithmSemanticProgram declarative;
    AlgorithmSemanticBuildReport report;
    if (!BuildAlgorithmSemanticProgram(
            MakeDeclarative(),
            declarative,
            report)
        || !report.Success()
        || declarative.backend != AlgorithmSemanticBackend::Declarative
        || declarative.source.virtualPath
            != "algorithms/declarative.dalgorithm"
        || declarative.stages.size() != 1
        || declarative.stages.begin()->second.size() != 1
        || declarative.stages.begin()->second.front().kind
            != AlgorithmSemanticStatementKind::Effect
        || !CheckEffect(
            declarative.stages.begin()->second.front().effectBlock))
    {
        std::cerr << "Declarative Semantic IR normalization mismatch\n";
        return 1;
    }

    AlgorithmSemanticProgram script;
    if (!BuildAlgorithmSemanticProgram(MakeScript(), script, report)
        || !report.Success()
        || script.backend != AlgorithmSemanticBackend::ControlledScript
        || script.stages.size() != 1
        || script.stages.begin()->second.size() != 2
        || script.stages.begin()->second[0].kind
            != AlgorithmSemanticStatementKind::Effect
        || script.stages.begin()->second[1].kind
            != AlgorithmSemanticStatementKind::Control
        || script.stages.begin()->second[1].control.kind
            != ControlledScriptInstructionKind::Halt
        || !CheckEffect(script.stages.begin()->second[0].effectBlock))
    {
        std::cerr << "Controlled Script Semantic IR normalization mismatch\n";
        return 2;
    }

    AlgorithmDescriptor native = MakeDeclarative();
    native.backend = AlgorithmBackend::Native;
    native.program = {};
    AlgorithmSemanticProgram rejected;
    if (BuildAlgorithmSemanticProgram(native, rejected, report)
        || report.issues.size() != 1
        || report.issues.front().code
            != AlgorithmSemanticBuildIssueCode::UnsupportedBackend)
    {
        std::cerr << "Native Algorithm unexpectedly produced authored IR\n";
        return 3;
    }

    std::cout << "Algorithm Semantic IR probe: passed\n";
    return 0;
}
