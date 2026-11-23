#include "algorithm_semantic_ir.hpp"

#include <utility>

namespace dillen::kernel {

namespace {

AlgorithmSemanticType ExactType(const MechanismValue& value)
{
    AlgorithmSemanticType type;
    type.typeClass = AlgorithmSemanticTypeClass::ExactValue;
    type.valueKind = value.Kind();
    return type;
}

AlgorithmSemanticExpression ExpressionFromReadPath(
    const AlgorithmReadPathDefinition& source,
    AlgorithmSourceSpan sourceSpan
)
{
    AlgorithmSemanticExpression expression;
    AlgorithmSemanticExpressionNode node;
    node.sourceSpan = sourceSpan;
    if (source.root == AlgorithmReadRoot::Constant)
    {
        node.kind = AlgorithmSemanticExpressionKind::Constant;
        node.constant = source.constant;
        node.type = ExactType(source.constant);
    }
    else if (source.root == AlgorithmReadRoot::EventPayload)
    {
        node.kind = AlgorithmSemanticExpressionKind::EventPayload;
    }
    else
    {
        node.kind = AlgorithmSemanticExpressionKind::ReadPath;
        node.readPath = std::make_shared<AlgorithmReadPathDefinition>(source);
    }
    expression.nodes.push_back(std::move(node));
    expression.root = 0;
    return expression;
}

AlgorithmSemanticExpression ConstantExpression(
    const MechanismValue& value,
    AlgorithmSourceSpan sourceSpan
)
{
    AlgorithmReadPathDefinition path;
    path.root = AlgorithmReadRoot::Constant;
    path.constant = value;
    return ExpressionFromReadPath(path, sourceSpan);
}

AlgorithmSemanticExpression EventPayloadExpression(
    AlgorithmSourceSpan sourceSpan
)
{
    AlgorithmReadPathDefinition path;
    path.root = AlgorithmReadRoot::EventPayload;
    return ExpressionFromReadPath(path, sourceSpan);
}

AlgorithmSemanticExpression ComputedExpression(
    const AlgorithmInstructionDefinition& source
)
{
    AlgorithmSemanticExpression output = ExpressionFromReadPath(
        source.left,
        source.sourceSpan
    );
    if (!source.hasRight)
    {
        return output;
    }
    AlgorithmSemanticExpression right = ExpressionFromReadPath(
        source.right,
        source.sourceSpan
    );
    const AlgorithmSemanticExpressionNodeId rightOffset =
        static_cast<AlgorithmSemanticExpressionNodeId>(output.nodes.size());
    for (AlgorithmSemanticExpressionNode& node : right.nodes)
    {
        if (node.left != kInvalidAlgorithmSemanticExpressionNode)
        {
            node.left += rightOffset;
        }
        if (node.right != kInvalidAlgorithmSemanticExpressionNode)
        {
            node.right += rightOffset;
        }
        output.nodes.push_back(std::move(node));
    }
    AlgorithmSemanticExpressionNode binary;
    binary.kind = AlgorithmSemanticExpressionKind::Binary;
    binary.type.typeClass = AlgorithmSemanticTypeClass::Numeric;
    binary.binaryOperator = source.binaryOperator;
    binary.left = output.root;
    binary.right = right.root + rightOffset;
    binary.sourceSpan = source.sourceSpan;
    output.nodes.push_back(std::move(binary));
    output.root = static_cast<AlgorithmSemanticExpressionNodeId>(
        output.nodes.size() - 1
    );
    return output;
}

AlgorithmSemanticPredicate BuildPredicate(
    const AlgorithmConditionDefinition& source
)
{
    AlgorithmSemanticPredicate output;
    output.compatibilityEncoding = source.kind;
    output.compare = source.compare;
    output.queryKind = source.queryKind;
    output.queryType = source.queryType;
    output.minimumCount = source.minimumCount;
    output.eventType = source.eventType;
    output.rngStream = source.rngStream;
    output.rngOffset = source.rngOffset;
    output.rngModulo = source.rngModulo;
    output.rngEquals = source.rngEquals;
    output.sourceSpan = source.sourceSpan;
    switch (source.kind)
    {
    case AlgorithmConditionKind::SelfFieldEquals:
    {
        output.kind = AlgorithmSemanticPredicateKind::Compare;
        AlgorithmReadPathDefinition left;
        left.root = AlgorithmReadRoot::SelfField;
        left.selfField = source.field;
        output.left = ExpressionFromReadPath(left, source.sourceSpan);
        output.right = ConstantExpression(source.value, source.sourceSpan);
        output.compare = AlgorithmCompareOperator::Equal;
        break;
    }
    case AlgorithmConditionKind::Compare:
        output.kind = AlgorithmSemanticPredicateKind::Compare;
        output.left = ExpressionFromReadPath(
            source.left,
            source.sourceSpan
        );
        output.right = ExpressionFromReadPath(
            source.right,
            source.sourceSpan
        );
        break;
    case AlgorithmConditionKind::QueryCountAtLeast:
        output.kind = AlgorithmSemanticPredicateKind::QueryCountAtLeast;
        break;
    case AlgorithmConditionKind::ScheduledEventTypeEquals:
        output.kind =
            AlgorithmSemanticPredicateKind::ScheduledEventTypeEquals;
        break;
    case AlgorithmConditionKind::RngModuloEquals:
        output.kind = AlgorithmSemanticPredicateKind::RngModuloEquals;
        break;
    }
    return output;
}

AlgorithmSemanticEffect BuildEffect(
    const AlgorithmInstructionDefinition& source
)
{
    AlgorithmSemanticEffect output;
    auto operation = std::make_shared<AlgorithmInstructionDefinition>(source);
    output.operation = operation;
    operation->conditions.clear();
    output.sourceSpan = source.sourceSpan;
    switch (source.kind)
    {
    case AlgorithmInstructionKind::SetField:
    case AlgorithmInstructionKind::AddField:
        output.operand = source.operandFromPayload
            ? EventPayloadExpression(source.sourceSpan)
            : ConstantExpression(source.operand, source.sourceSpan);
        operation->operand = {};
        operation->operandFromPayload = false;
        break;
    case AlgorithmInstructionKind::SetFieldComputed:
    case AlgorithmInstructionKind::AddFieldComputed:
    case AlgorithmInstructionKind::SetComponentFieldComputed:
    case AlgorithmInstructionKind::SetComponentFieldByRoleComputed:
        output.operand = ComputedExpression(source);
        operation->left = {};
        operation->right = {};
        operation->hasRight = false;
        break;
    case AlgorithmInstructionKind::SetComponentField:
    case AlgorithmInstructionKind::SetComponentFieldByRole:
        output.operand = ConstantExpression(source.operand, source.sourceSpan);
        operation->operand = {};
        break;
    case AlgorithmInstructionKind::ScheduleEvent:
        output.operand = ConstantExpression(source.payload, source.sourceSpan);
        operation->payload = {};
        break;
    case AlgorithmInstructionKind::InvokeCapability:
        output.operand = source.payloadComputed
            ? ExpressionFromReadPath(source.payloadSource, source.sourceSpan)
            : ConstantExpression(source.payload, source.sourceSpan);
        operation->payload = {};
        operation->payloadComputed = false;
        operation->payloadSource = {};
        break;
    default:
        break;
    }
    return output;
}

AlgorithmSemanticEffectBlock BuildEffectBlock(
    const AlgorithmInstructionDefinition& source
)
{
    AlgorithmSemanticEffectBlock output;
    output.scope.root = AlgorithmSemanticScopeRootKind::Invocation;
    output.scope.type.typeClass = AlgorithmSemanticTypeClass::Reference;
    output.scope.type.valueKind = MechanismValueKind::Reference;
    output.scope.type.cardinality =
        AlgorithmSemanticCardinality::ExactlyOne;
    output.scope.type.referenceKind =
        MechanismReferenceKind::MechanismInstance;
    output.scope.sourceSpan = source.sourceSpan;
    output.sourceSpan = source.sourceSpan;
    output.effects.push_back(BuildEffect(source));
    if (source.conditions.size() == 1)
    {
        output.trigger = BuildPredicate(source.conditions.front());
    }
    else if (!source.conditions.empty())
    {
        AlgorithmSemanticPredicate trigger;
        trigger.kind = AlgorithmSemanticPredicateKind::And;
        trigger.sourceSpan = source.sourceSpan;
        trigger.children.reserve(source.conditions.size());
        for (const AlgorithmConditionDefinition& condition : source.conditions)
        {
            trigger.children.push_back(BuildPredicate(condition));
        }
        output.trigger = std::move(trigger);
    }
    return output;
}

bool RootNode(
    const AlgorithmSemanticExpression& expression,
    const AlgorithmSemanticExpressionNode*& output
)
{
    if (expression.root == kInvalidAlgorithmSemanticExpressionNode
        || expression.root >= expression.nodes.size())
    {
        return false;
    }
    output = &expression.nodes[expression.root];
    return true;
}

bool MaterializeReadPathNode(
    const AlgorithmSemanticExpressionNode& node,
    AlgorithmReadPathDefinition& output
)
{
    switch (node.kind)
    {
    case AlgorithmSemanticExpressionKind::Constant:
        output = {};
        output.root = AlgorithmReadRoot::Constant;
        output.constant = node.constant;
        return true;
    case AlgorithmSemanticExpressionKind::EventPayload:
        output = {};
        output.root = AlgorithmReadRoot::EventPayload;
        return true;
    case AlgorithmSemanticExpressionKind::ReadPath:
        if (!node.readPath) return false;
        output = *node.readPath;
        return true;
    case AlgorithmSemanticExpressionKind::Binary:
        return false;
    }
    return false;
}

bool MaterializeReadPath(
    const AlgorithmSemanticExpression& expression,
    AlgorithmReadPathDefinition& output
)
{
    const AlgorithmSemanticExpressionNode* root = nullptr;
    return RootNode(expression, root)
        && MaterializeReadPathNode(*root, output);
}

bool MaterializeComputation(
    const AlgorithmSemanticExpression& expression,
    AlgorithmInstructionDefinition& output
)
{
    const AlgorithmSemanticExpressionNode* root = nullptr;
    if (!RootNode(expression, root))
    {
        return false;
    }
    output.left = {};
    output.right = {};
    output.hasRight = false;
    if (root->kind != AlgorithmSemanticExpressionKind::Binary)
    {
        return MaterializeReadPathNode(*root, output.left);
    }
    if (root->left >= expression.nodes.size()
        || root->right >= expression.nodes.size()
        || !MaterializeReadPathNode(
            expression.nodes[root->left],
            output.left)
        || !MaterializeReadPathNode(
            expression.nodes[root->right],
            output.right))
    {
        return false;
    }
    output.hasRight = true;
    output.binaryOperator = root->binaryOperator;
    return true;
}

bool MaterializePredicate(
    const AlgorithmSemanticPredicate& source,
    AlgorithmConditionDefinition& output
)
{
    output = {};
    output.kind = source.compatibilityEncoding;
    output.queryKind = source.queryKind;
    output.queryType = source.queryType;
    output.minimumCount = source.minimumCount;
    output.eventType = source.eventType;
    output.rngStream = source.rngStream;
    output.rngOffset = source.rngOffset;
    output.rngModulo = source.rngModulo;
    output.rngEquals = source.rngEquals;
    output.sourceSpan = source.sourceSpan;
    if (source.kind != AlgorithmSemanticPredicateKind::Compare)
    {
        return true;
    }
    if (source.compatibilityEncoding == AlgorithmConditionKind::SelfFieldEquals)
    {
        AlgorithmReadPathDefinition left;
        const AlgorithmSemanticExpressionNode* right = nullptr;
        if (!MaterializeReadPath(source.left, left)
            || left.root != AlgorithmReadRoot::SelfField
            || !RootNode(source.right, right)
            || right->kind != AlgorithmSemanticExpressionKind::Constant)
        {
            return false;
        }
        output.field = std::move(left.selfField);
        output.value = right->constant;
        return true;
    }
    output.compare = source.compare;
    return MaterializeReadPath(source.left, output.left)
        && MaterializeReadPath(source.right, output.right);
}

}

bool AlgorithmSemanticBuildReport::Success() const noexcept
{
    return issues.empty();
}

bool BuildAlgorithmSemanticProgram(
    const AlgorithmDescriptor& source,
    AlgorithmSemanticProgram& output,
    AlgorithmSemanticBuildReport& report
)
{
    output = {};
    report = {};
    if (source.backend == AlgorithmBackend::Native)
    {
        report.issues.push_back({
            AlgorithmSemanticBuildIssueCode::UnsupportedBackend,
            source.source.declarationSpan,
            "Native Algorithms do not have an authored Semantic IR"
        });
        return false;
    }
    if (source.semanticProgram)
    {
        if (source.backend != AlgorithmBackend::Declarative
            || source.semanticProgram->stages.empty())
        {
            report.issues.push_back({
                AlgorithmSemanticBuildIssueCode::InvalidSourceProgram,
                source.source.declarationSpan,
                "authored Semantic IR requires a non-empty declarative program"
            });
            return false;
        }
        output = *source.semanticProgram;
        output.algorithm = source.id;
        output.canonicalName = source.canonicalName;
        output.version = source.version;
        output.backend = AlgorithmSemanticBackend::Declarative;
        output.entryPoints = source.entryPoints;
        output.source = source.source;
        return true;
    }
    const bool valid = source.backend == AlgorithmBackend::Declarative
        ? IsValidAlgorithmProgram(source.program, source.entryPoints)
        : IsValidControlledScriptProgram(source.script, source.entryPoints);
    if (!valid)
    {
        report.issues.push_back({
            AlgorithmSemanticBuildIssueCode::InvalidSourceProgram,
            source.source.declarationSpan,
            "Algorithm source program is structurally invalid"
        });
        return false;
    }
    output.algorithm = source.id;
    output.canonicalName = source.canonicalName;
    output.version = source.version;
    output.backend = source.backend == AlgorithmBackend::Declarative
        ? AlgorithmSemanticBackend::Declarative
        : AlgorithmSemanticBackend::ControlledScript;
    output.entryPoints = source.entryPoints;
    output.source = source.source;
    if (source.backend == AlgorithmBackend::Declarative)
    {
        for (const auto& stage : source.program.stages)
        {
            std::vector<AlgorithmSemanticStatement> statements;
            statements.reserve(stage.second.size());
            for (const AlgorithmInstructionDefinition& instruction
                : stage.second)
            {
                AlgorithmSemanticStatement statement;
                statement.kind = AlgorithmSemanticStatementKind::Effect;
                statement.effectBlock = BuildEffectBlock(instruction);
                statement.sourceSpan = instruction.sourceSpan;
                AlgorithmInstructionDefinition restored;
                if (!MaterializeAlgorithmEffectBlock(
                        statement.effectBlock,
                        restored))
                {
                    report.issues.push_back({
                        AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        instruction.sourceSpan,
                        "Algorithm Effect could not be represented by the "
                        "Semantic IR"
                    });
                    output = {};
                    return false;
                }
                statements.push_back(std::move(statement));
            }
            output.stages.emplace(stage.first, std::move(statements));
        }
        return true;
    }

    output.state = source.script.state;
    for (const auto& stage : source.script.stages)
    {
        std::vector<AlgorithmSemanticStatement> statements;
        statements.reserve(stage.second.size());
        for (const ControlledScriptInstructionDefinition& instruction
            : stage.second)
        {
            AlgorithmSemanticStatement statement;
            statement.sourceSpan = instruction.sourceSpan;
            if (instruction.kind == ControlledScriptInstructionKind::Transact)
            {
                statement.kind = AlgorithmSemanticStatementKind::Effect;
                statement.effectBlock = BuildEffectBlock(instruction.action);
                AlgorithmInstructionDefinition restored;
                if (!MaterializeAlgorithmEffectBlock(
                        statement.effectBlock,
                        restored))
                {
                    report.issues.push_back({
                        AlgorithmSemanticBuildIssueCode::InvalidExpression,
                        instruction.sourceSpan,
                        "Controlled Script Effect could not be represented "
                        "by the Semantic IR"
                    });
                    output = {};
                    return false;
                }
            }
            else
            {
                statement.kind = AlgorithmSemanticStatementKind::Control;
                statement.control.kind = instruction.kind;
                statement.control.state = instruction.state;
                statement.control.field = instruction.field;
                statement.control.operand = instruction.operand;
                statement.control.lifecycle = instruction.lifecycle;
                statement.control.targetInstruction =
                    instruction.targetInstruction;
                statement.control.sourceSpan = instruction.sourceSpan;
            }
            statements.push_back(std::move(statement));
        }
        output.stages.emplace(stage.first, std::move(statements));
    }
    return true;
}

bool MaterializeAlgorithmInstruction(
    const AlgorithmSemanticEffect& source,
    AlgorithmInstructionDefinition& output
)
{
    if (!source.operation) return false;
    output = *source.operation;
    output.conditions.clear();
    output.sourceSpan = source.sourceSpan;
    if (!source.operand)
    {
        return true;
    }
    const AlgorithmSemanticExpressionNode* root = nullptr;
    if (!RootNode(*source.operand, root))
    {
        return false;
    }
    switch (output.kind)
    {
    case AlgorithmInstructionKind::SetField:
    case AlgorithmInstructionKind::AddField:
        if (root->kind == AlgorithmSemanticExpressionKind::EventPayload)
        {
            output.operandFromPayload = true;
            return true;
        }
        if (root->kind != AlgorithmSemanticExpressionKind::Constant)
        {
            return false;
        }
        output.operand = root->constant;
        return true;
    case AlgorithmInstructionKind::SetFieldComputed:
    case AlgorithmInstructionKind::AddFieldComputed:
    case AlgorithmInstructionKind::SetComponentFieldComputed:
    case AlgorithmInstructionKind::SetComponentFieldByRoleComputed:
        return MaterializeComputation(*source.operand, output);
    case AlgorithmInstructionKind::SetComponentField:
    case AlgorithmInstructionKind::SetComponentFieldByRole:
        if (root->kind != AlgorithmSemanticExpressionKind::Constant)
        {
            return false;
        }
        output.operand = root->constant;
        return true;
    case AlgorithmInstructionKind::ScheduleEvent:
        if (root->kind != AlgorithmSemanticExpressionKind::Constant)
        {
            return false;
        }
        output.payload = root->constant;
        return true;
    case AlgorithmInstructionKind::InvokeCapability:
        if (root->kind == AlgorithmSemanticExpressionKind::Constant)
        {
            output.payload = root->constant;
            return true;
        }
        output.payloadComputed = true;
        return MaterializeReadPath(*source.operand, output.payloadSource);
    default:
        return false;
    }
}


bool MaterializeAlgorithmEffectBlock(
    const AlgorithmSemanticEffectBlock& source,
    AlgorithmInstructionDefinition& output
)
{
    if (source.scope.root != AlgorithmSemanticScopeRootKind::Invocation
        || !source.scope.steps.empty()
        || !source.scope.filters.empty()
        || !source.blocks.empty()
        || source.effects.size() != 1
        || source.effects.front().kind
            != AlgorithmSemanticEffectKind::CompatibilityInstruction
        || !MaterializeAlgorithmInstruction(source.effects.front(), output))
    {
        return false;
    }
    const auto append = [&](const auto& self,
                            const AlgorithmSemanticPredicate& predicate)
        -> bool
    {
        if (predicate.kind == AlgorithmSemanticPredicateKind::And)
        {
            for (const AlgorithmSemanticPredicate& child : predicate.children)
            {
                if (!self(self, child)) return false;
            }
            return true;
        }
        AlgorithmConditionDefinition condition;
        if (!MaterializePredicate(predicate, condition))
        {
            return false;
        }
        output.conditions.push_back(std::move(condition));
        return true;
    };
    return !source.trigger || append(append, *source.trigger);
}

}
