#include "algorithm_semantic_ir.hpp"

#include <utility>
#include <vector>

namespace dillen::kernel {

namespace {

using Scope = AlgorithmSemanticScope;
using Predicate = AlgorithmSemanticPredicate;
using Block = AlgorithmSemanticEffectBlock;

using Kind = detail::SemanticOwnedKind;
using Link = detail::SemanticOwnedLink;

    struct CopyItem
    {
            Kind kind;
            const void* from;
            void* to;
    };
    void CopyScopePredicateIterative(CopyItem root)
    {
    std::vector<CopyItem> pending;
    pending.push_back(root);

    while (!pending.empty())
    {
        const CopyItem item = pending.back();
        pending.pop_back();

        if (item.kind == Kind::Scope)
        {
            const auto& from =
                *static_cast<const Scope*>(item.from);

            auto& to =
                *static_cast<Scope*>(item.to);
            to.collection = from.collection;
            to.graphStart = from.graphStart;
            to.graphGoal = from.graphGoal;
            to.graphCost = from.graphCost;
            to.graphFrom = from.graphFrom;
            to.graphFromSlot = from.graphFromSlot;
            to.graphNodeLimit = from.graphNodeLimit;
            to.graphIncludeStart = from.graphIncludeStart;
            to.graphOrder = from.graphOrder;
            to.graphDistanceAvailable =
                from.graphDistanceAvailable;

            to.name = from.name;
            to.contextSlot = from.contextSlot;
            to.root = from.root;
            to.contextName = from.contextName;
            to.sourceContextSlot = from.sourceContextSlot;
            to.role = from.role;
            to.roleSlot = from.roleSlot;
            to.contextRole = from.contextRole;

            to.queryKind = from.queryKind;
            to.queryType = from.queryType;
            to.staticDefinition = from.staticDefinition;
            to.staticDefinitionType = from.staticDefinitionType;
            to.requiredEntityType = from.requiredEntityType;

            to.steps = from.steps;
            to.filters = from.filters;
            to.subjectKind = from.subjectKind;
            to.type = from.type;
            to.sourceSpan = from.sourceSpan;
            to.graphNeighbors.resize(
                from.graphNeighbors.size());

            to.predicates.resize(
                from.predicates.size());

            for (std::size_t i = from.predicates.size();
                 i-- > 0;)
            {
                pending.push_back({
                    Kind::Predicate,
                    &from.predicates[i],
                    &to.predicates[i]
                });
            }

            for (std::size_t i = from.graphNeighbors.size();
                 i-- > 0;)
            {
                pending.push_back({
                    Kind::Scope,
                    &from.graphNeighbors[i],
                    &to.graphNeighbors[i]
                });
            }
        }
        else if (item.kind == Kind::Predicate)
        {
            const auto& from =
                *static_cast<const Predicate*>(item.from);

            auto& to =
                *static_cast<Predicate*>(item.to);

            to.kind = from.kind;
            to.compatibilityEncoding =
                from.compatibilityEncoding;
            to.literal = from.literal;

            to.left = from.left;
            to.right = from.right;
            to.compare = from.compare;

            to.queryKind = from.queryKind;
            to.queryType = from.queryType;
            to.minimumCount = from.minimumCount;
            to.maximumCount = from.maximumCount;

            to.eventType = from.eventType;
            to.rngStream = from.rngStream;
            to.rngOffset = from.rngOffset;
            to.rngModulo = from.rngModulo;
            to.rngEquals = from.rngEquals;
            to.sourceSpan = from.sourceSpan;

            to.children.resize(from.children.size());

            if (from.scope)
                to.scope.emplace();

            for (std::size_t i = from.children.size();
                 i-- > 0;)
            {
                pending.push_back({
                    Kind::Predicate,
                    &from.children[i],
                    &to.children[i]
                });
            }

            if (from.scope)
            {
                pending.push_back({
                    Kind::Scope,
                    &*from.scope,
                    &*to.scope
                });
            }
        }
    }
}
    void CopyBlockIterative(
        const Block& source,
        Block& output)
    {
    struct Frame
    {
        const Block* from;
        Block* to;
        std::size_t next = 0;
    };

    const auto copyOne = [](
        const Block& from,
        Block& to)
    {
        to.scope = from.scope;
        to.trigger = from.trigger;

        to.requireTrigger = from.requireTrigger;
        to.minimumMatches = from.minimumMatches;
        to.maximumMatches = from.maximumMatches;
        to.effects = from.effects;
        to.sequence = from.sequence;
        to.selectionStream = from.selectionStream;
        to.weights = from.weights;
        to.templateCall = from.templateCall;
        to.sourceSpan = from.sourceSpan;

        to.blocks.resize(from.blocks.size());
    };

    copyOne(source, output);

    std::vector<Frame> pending;
    pending.push_back({&source, &output});

    while (!pending.empty())
    {
        Frame& top = pending.back();

        if (top.next == top.from->blocks.size())
        {
            pending.pop_back();
            continue;
        }

        const std::size_t index = top.next++;

        const Block* from =
            &top.from->blocks[index];

        Block* to =
            &top.to->blocks[index];

        copyOne(*from, *to);

        pending.push_back({from, to});
    }
}
    Link NextChild(Link current, std::size_t index) noexcept
    {
        if (current.kind == Kind::Scope)
    {
        auto& node =
            *static_cast<Scope*>(current.node);

        if (index < node.graphNeighbors.size())
        {
            return {
                &node.graphNeighbors[index],
                Kind::Scope
            };
        }

        index -= node.graphNeighbors.size();

        if (index < node.predicates.size())
        {
            return {
                &node.predicates[index],
                Kind::Predicate
            };
        }
    }
    else if (current.kind == Kind::Predicate)
    {
        auto& node =
            *static_cast<Predicate*>(current.node);

        if (node.scope)
        {
            if (index == 0)
                return {&*node.scope, Kind::Scope};

            --index;
        }

        if (index < node.children.size())
        {
            return {
                &node.children[index],
                Kind::Predicate
            };
        }
    }
    else
    {
        auto& node =
            *static_cast<Block*>(current.node);

        if (index == 0)
            return {&node.scope, Kind::Scope};

        --index;

        if (node.trigger)
        {
            if (index == 0)
                return {&*node.trigger, Kind::Predicate};

            --index;
        }

        if (index < node.blocks.size())
        {
            return {
                &node.blocks[index],
                Kind::Block
            };
        }
    }

    return {};
}
    Link& Parent(Link current) noexcept
    {
        if (current.kind == Kind::Scope)
    {
        return static_cast<Scope*>(
            current.node)->destructionParent_;
    }

    if (current.kind == Kind::Predicate)
    {
        return static_cast<Predicate*>(
            current.node)->destructionParent_;
    }

    return static_cast<Block*>(
        current.node)->destructionParent_;
}

    std::size_t& Cursor(Link current) noexcept
    {
    if (current.kind == Kind::Scope)
    {
        return static_cast<Scope*>(
            current.node)->destructionNextChild_;
    }

    if (current.kind == Kind::Predicate)
    {
        return static_cast<Predicate*>(
            current.node)->destructionNextChild_;
    }
    return static_cast<Block*>(
        current.node)->destructionNextChild_;
}
    void Finish(Link current) noexcept
    {
    if (current.kind == Kind::Scope)
    {
        auto& node =
            *static_cast<Scope*>(current.node);

        node.graphNeighbors.clear();
        node.predicates.clear();
    }
    else if (current.kind == Kind::Predicate)
    {
        auto& node =
            *static_cast<Predicate*>(current.node);

        node.children.clear();
        node.scope.reset();
    }
    else
    {
        auto& node =
            *static_cast<Block*>(current.node);

        node.blocks.clear();
        node.trigger.reset();
    }
}
    void DrainOwnedChildren(Link root) noexcept
    {
    Parent(root) = {};
    Cursor(root) = 0;

    Link current = root;

    while (true)
    {
        const Link child =
            NextChild(current, Cursor(current));

        if (child.node)
        {
            ++Cursor(current);

            Parent(child) = current;
            Cursor(child) = 0;

            current = child;
            continue;
        }
        const Link parent = Parent(current);
        Finish(current);

        Parent(current) = {};

        if (!parent.node)
            break;

        current = parent;
    }
}
    void ReleaseAggregateDeferred(
    std::shared_ptr<AlgorithmSemanticAggregate> aggregate) noexcept
    {
    if (!aggregate)
        return;
    if (aggregate.use_count() > 1)
        return;

    struct Reaper
    {
        std::shared_ptr<AlgorithmSemanticAggregate> head;
        bool active = false;
    };

    static thread_local Reaper state;

    aggregate->destructionNext_ =
        std::move(state.head);

    state.head = std::move(aggregate);

    if (state.active)
        return;

    state.active = true;

    while (state.head)
    {
        auto current = std::move(state.head);

        state.head =
            std::move(current->destructionNext_);
        current.reset();
    }

    state.active = false;
}

// TemplateCall 
    void ReleaseTemplateCallDeferred(
    std::shared_ptr<AlgorithmSemanticTemplateCall> call) noexcept
    {
    if (!call)
        return;

    if (call.use_count() > 1)
        return;

    struct Reaper
    {
        std::shared_ptr<AlgorithmSemanticTemplateCall> head;
        bool active = false;
    };

    static thread_local Reaper state;

    call->destructionNext_ =
        std::move(state.head);

    state.head = std::move(call);

    if (state.active)
        return;

    state.active = true;

    while (state.head)
    {
        auto current = std::move(state.head);

        state.head =
            std::move(current->destructionNext_);

        current.reset();
    }

    state.active = false;
}

} 

// ============================================================
// Expression
// ============================================================

    AlgorithmSemanticExpression&
    AlgorithmSemanticExpression::operator=(
    const AlgorithmSemanticExpression& other)
    {
    if (this != &other)
    {
        AlgorithmSemanticExpression copy(other);
        *this = std::move(copy);
    }

    return *this;
}

    AlgorithmSemanticExpression&
    AlgorithmSemanticExpression::operator=(
    AlgorithmSemanticExpression&& other) noexcept
    {
    if (this != &other)
    {
        AlgorithmSemanticExpression old;
        old.nodes.swap(nodes);

        nodes = std::move(other.nodes);
        root = other.root;
    }

    return *this;
}

    AlgorithmSemanticExpression::~AlgorithmSemanticExpression() noexcept
{
    for (auto& node : nodes)
    {
        ReleaseAggregateDeferred(
            std::move(node.aggregate));
    }
}

// ============================================================
// Scope
// ============================================================

AlgorithmSemanticScope::AlgorithmSemanticScope(
    const AlgorithmSemanticScope& other)
{
    CopyScopePredicateIterative({
        Kind::Scope,
        &other,
        this
    });
}

AlgorithmSemanticScope&
AlgorithmSemanticScope::operator=(
    const AlgorithmSemanticScope& other)
{
    if (this != &other)
    {
        AlgorithmSemanticScope copied(other);
        *this = std::move(copied);
    }

    return *this;
}

AlgorithmSemanticScope::AlgorithmSemanticScope(
    AlgorithmSemanticScope&&) noexcept = default;

AlgorithmSemanticScope&
AlgorithmSemanticScope::operator=(
    AlgorithmSemanticScope&&) noexcept = default;

AlgorithmSemanticScope::~AlgorithmSemanticScope() noexcept
{
    DrainOwnedChildren({
        this,
        Kind::Scope
    });
}

// ============================================================
// Predicate
// ============================================================

AlgorithmSemanticPredicate::AlgorithmSemanticPredicate(
    const AlgorithmSemanticPredicate& other)
{
    CopyScopePredicateIterative({
        Kind::Predicate,
        &other,
        this
    });
}

AlgorithmSemanticPredicate&
AlgorithmSemanticPredicate::operator=(
    const AlgorithmSemanticPredicate& other)
{
    if (this != &other)
    {
        AlgorithmSemanticPredicate copied(other);
        *this = std::move(copied);
    }

    return *this;
}

AlgorithmSemanticPredicate::AlgorithmSemanticPredicate(
    AlgorithmSemanticPredicate&&) noexcept = default;

AlgorithmSemanticPredicate&
AlgorithmSemanticPredicate::operator=(
    AlgorithmSemanticPredicate&&) noexcept = default;

AlgorithmSemanticPredicate::~AlgorithmSemanticPredicate() noexcept
{
    DrainOwnedChildren({
        this,
        Kind::Predicate
    });
}

// ============================================================
// EffectBlock
// ============================================================

AlgorithmSemanticEffectBlock::AlgorithmSemanticEffectBlock(
    const AlgorithmSemanticEffectBlock& other)
{
    CopyBlockIterative(other, *this);
}

AlgorithmSemanticEffectBlock&
AlgorithmSemanticEffectBlock::operator=(
    const AlgorithmSemanticEffectBlock& other)
{
    if (this != &other)
    {
        AlgorithmSemanticEffectBlock copied(other);
        *this = std::move(copied);
    }

    return *this;
}

AlgorithmSemanticEffectBlock::AlgorithmSemanticEffectBlock(AlgorithmSemanticEffectBlock&&) noexcept = default;
AlgorithmSemanticEffectBlock&AlgorithmSemanticEffectBlock::operator=(AlgorithmSemanticEffectBlock&&) noexcept = default;
AlgorithmSemanticEffectBlock::~AlgorithmSemanticEffectBlock() noexcept
{
    DrainOwnedChildren({
        this,
        Kind::Block
    });
    ReleaseTemplateCallDeferred(
        std::move(templateCall));
}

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
    if (!source.trigger)
        return true;
    std::vector<const AlgorithmSemanticPredicate*> pending;
    pending.push_back(&*source.trigger);
    while (!pending.empty())
    {
        const auto* predicate = pending.back();
        pending.pop_back();

        if (predicate->kind == AlgorithmSemanticPredicateKind::And)
        {
            for (auto it = predicate->children.rbegin();
                 it != predicate->children.rend(); ++it)
            {
                pending.push_back(&*it);
            }

            continue;
        }
        AlgorithmConditionDefinition condition;
        if (!MaterializePredicate(*predicate, condition))
            return false;
        output.conditions.push_back(std::move(condition));
    }
    return true;
}


}
