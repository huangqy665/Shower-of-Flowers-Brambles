#include "algorithm_registry.hpp"

#include "algorithm_semantic_ir.hpp"

#include <algorithm>
#include <array>
#include <unordered_set>
#include <utility>
#include <vector>

namespace dillen::kernel {

namespace {

bool ProgramFitsInstructionBudget(
    const AlgorithmProgramDefinition& program,
    const AlgorithmExecutionPolicy& policy
) noexcept
{
    for (const auto& stage : program.stages)
    {
        if (stage.second.size() > policy.instructionBudget)
        {
            return false;
        }
    }
    return true;
}


bool CountSemanticEffects(
    const AlgorithmSemanticEffectBlock& block,
    std::size_t limit,
    std::size_t& count,
    std::array<const AlgorithmSemanticEffectTemplate*, 32>& activeTemplates,
    std::size_t templateDepth = 0
) noexcept
{
    struct Frame
    {
        const AlgorithmSemanticEffectBlock* block;
        std::size_t nextChild = 0;
        std::size_t templateDepth = 0;
        bool counted = false;
        bool templateVisited = false;
    };

    try
    {
        std::vector<Frame> work;
        work.push_back({&block, 0, templateDepth, false, false});

        while (!work.empty())
        {
            Frame& frame = work.back();
            const auto& current = *frame.block;

            if (!frame.counted)
            {
                if (count > limit
                    || current.effects.size() > limit - count)
                    return false;

                count += current.effects.size();
                frame.counted = true;
            }
            if (frame.nextChild < current.blocks.size())
            {
                const auto* child =
                    &current.blocks[frame.nextChild++];

                const auto depth = frame.templateDepth;

                work.push_back({
                    child, 0, depth, false, false
                });
                continue;
            }
            if (!frame.templateVisited && current.templateCall)
            {
                frame.templateVisited = true;

                const auto* definition =
                    current.templateCall->definition.get();

                const auto depth = frame.templateDepth;

                if (!definition
                    || depth >= activeTemplates.size()
                    || std::find(
                        activeTemplates.begin(),
                        activeTemplates.begin() + depth,
                        definition
                    ) != activeTemplates.begin() + depth)
                {
                    return false;
                }
                activeTemplates[depth] = definition;

                work.push_back({
                    &definition->body,
                    0,
                    depth + 1,
                    false,
                    false
                });
                continue;
            }
            work.pop_back();
        }
        return true;
    }
    catch (...)
    {
        return false;
    }
}


bool SemanticProgramFitsContract(
    const AlgorithmSemanticProgram& program,
    AlgorithmEntryPoint entryPoints,
    const AlgorithmExecutionPolicy& policy
) noexcept
{
    std::uint32_t declared = 0;
    for (const auto& stage : program.stages)
    {
        const std::uint32_t value = static_cast<std::uint32_t>(stage.first);
        if (value == 0
            || (value & (value - 1)) != 0
            || !HasAlgorithmEntryPoint(entryPoints, stage.first))
        {
            return false;
        }
        declared |= value;
        std::size_t effects = 0;
        std::array<const AlgorithmSemanticEffectTemplate*, 32> activeTemplates{};
        for (const AlgorithmSemanticStatement& statement : stage.second)
        {
            if (statement.kind != AlgorithmSemanticStatementKind::Effect
                || !CountSemanticEffects(
                    statement.effectBlock,
                    policy.instructionBudget,
                    effects,
                    activeTemplates))
            {
                return false;
            }
        }
    }
    return declared == static_cast<std::uint32_t>(entryPoints);
}

bool IsBackendProgramValid(const AlgorithmDescriptor& descriptor) noexcept
{
    if (descriptor.backend == AlgorithmBackend::Declarative)
    {
        if (descriptor.semanticProgram)
        {
            return descriptor.program.stages.empty()
                && descriptor.script.stages.empty()
                && descriptor.script.state.empty()
                && !descriptor.semanticProgram->stages.empty()
                && SemanticProgramFitsContract(
                    *descriptor.semanticProgram,
                    descriptor.entryPoints,
                    descriptor.executionPolicy);
        }
        return descriptor.script.stages.empty()
            && descriptor.script.state.empty()
            && IsValidAlgorithmProgram(
                descriptor.program,
                descriptor.entryPoints)
            && ProgramFitsInstructionBudget(
                descriptor.program,
                descriptor.executionPolicy);
    }
    if (descriptor.backend == AlgorithmBackend::Script)
    {
        if (descriptor.semanticProgram)
        {
            return false;
        }
        return descriptor.program.stages.empty()
            && descriptor.executionPolicy.scriptSliceInstructionBudget
                <= descriptor.executionPolicy.instructionBudget
            && IsValidControlledScriptProgram(
                descriptor.script,
                descriptor.entryPoints)
            && ControlledScriptStateFootprint(
                [&descriptor]
                {
                    std::vector<MechanismValue> values;
                    values.reserve(descriptor.script.state.size());
                    for (const auto& state : descriptor.script.state)
                        values.push_back(state.initialValue);
                    return values;
                }()) <= descriptor.executionPolicy.scriptMemoryLimitBytes;
    }
    return descriptor.program.stages.empty()
        && descriptor.script.stages.empty()
        && descriptor.script.state.empty()
        && !descriptor.semanticProgram;
}

}

AlgorithmEntryPoint operator|(
    AlgorithmEntryPoint first,
    AlgorithmEntryPoint second
) noexcept
{
    return static_cast<AlgorithmEntryPoint>(
        static_cast<std::uint32_t>(first)
        | static_cast<std::uint32_t>(second)
    );
}

bool HasAlgorithmEntryPoint(
    AlgorithmEntryPoint value,
    AlgorithmEntryPoint flag
) noexcept
{
    return (static_cast<std::uint32_t>(value)
        & static_cast<std::uint32_t>(flag)) != 0;
}

AlgorithmRegisterResult AlgorithmRegistry::Register(
    AlgorithmDescriptor descriptor
)
{
    if (frozen_)
    {
        return AlgorithmRegisterResult::Frozen;
    }
    constexpr std::uint32_t validEntryPoints =
        static_cast<std::uint32_t>(AlgorithmEntryPoint::Create)
        | static_cast<std::uint32_t>(AlgorithmEntryPoint::Tick)
        | static_cast<std::uint32_t>(AlgorithmEntryPoint::Event)
        | static_cast<std::uint32_t>(AlgorithmEntryPoint::Command)
        | static_cast<std::uint32_t>(AlgorithmEntryPoint::Destroy);
    const std::uint32_t entryPoints =
        static_cast<std::uint32_t>(descriptor.entryPoints);
    if (!descriptor.id
        || descriptor.version == 0
        || descriptor.entryPoints == AlgorithmEntryPoint::None
        || !IsValidAlgorithmExecutionPolicy(descriptor.executionPolicy)
        || (entryPoints & ~validEntryPoints) != 0
        || !IsValidMechanismSymbol(descriptor.canonicalName)
        || descriptor.canonicalName
            != NormalizeMechanismSymbol(descriptor.canonicalName)
        || descriptor.id != StableAlgorithmId(descriptor.canonicalName))
    {
        return AlgorithmRegisterResult::InvalidDescriptor;
    }
    if (!IsBackendProgramValid(descriptor))
    {
        return AlgorithmRegisterResult::InvalidDescriptor;
    }
    const auto key = std::make_pair(
        descriptor.id.value,
        descriptor.version
    );
    if (indexByKey_.find(key) != indexByKey_.end())
    {
        return AlgorithmRegisterResult::DuplicateVersion;
    }
    for (const AlgorithmDescriptor& existing : descriptors_)
    {
        if (existing.id == descriptor.id
            && existing.canonicalName != descriptor.canonicalName)
        {
            return AlgorithmRegisterResult::IdCollision;
        }
    }
    std::unordered_set<std::uint64_t> capabilities;
    for (const CapabilityRequirement& capability
        : descriptor.requiredCapabilities)
    {
        if (!IsValidCapabilityRequirement(capability)
            || !capabilities.emplace(capability.capability.value).second)
        {
            return AlgorithmRegisterResult::InvalidDescriptor;
        }
    }

    const std::size_t index = descriptors_.size();
    descriptors_.push_back(std::move(descriptor));
    indexByKey_[key] = index;
    const auto latest = latestById_.find(key.first);
    if (latest == latestById_.end()
        || descriptors_[latest->second].version < key.second)
    {
        latestById_[key.first] = index;
    }
    return AlgorithmRegisterResult::Added;
}

void AlgorithmRegistry::Clear()
{
    if (frozen_)
    {
        return;
    }
    descriptors_.clear();
    indexByKey_.clear();
    latestById_.clear();
}

void AlgorithmRegistry::Freeze()
{
    if (frozen_)
    {
        return;
    }
    std::sort(
        descriptors_.begin(),
        descriptors_.end(),
        [](const AlgorithmDescriptor& first,
           const AlgorithmDescriptor& second)
        {
            if (first.id != second.id)
            {
                return first.id < second.id;
            }
            return first.version < second.version;
        }
    );
    RebuildIndexes();
    frozen_ = true;
}

bool AlgorithmRegistry::IsFrozen() const noexcept
{
    return frozen_;
}

std::size_t AlgorithmRegistry::Size() const noexcept
{
    return descriptors_.size();
}

const AlgorithmDescriptor* AlgorithmRegistry::Find(
    AlgorithmId id,
    std::uint32_t version
) const
{
    const auto iterator = indexByKey_.find({id.value, version});
    return iterator == indexByKey_.end()
        ? nullptr
        : &descriptors_[iterator->second];
}

const AlgorithmDescriptor* AlgorithmRegistry::Find(
    std::string_view canonicalName,
    std::uint32_t version
) const
{
    const AlgorithmId id = StableAlgorithmId(canonicalName);
    const AlgorithmDescriptor* descriptor = Find(id, version);
    return descriptor != nullptr
        && descriptor->canonicalName == canonicalName
        ? descriptor
        : nullptr;
}

const AlgorithmDescriptor* AlgorithmRegistry::Latest(AlgorithmId id) const
{
    const auto iterator = latestById_.find(id.value);
    return iterator == latestById_.end()
        ? nullptr
        : &descriptors_[iterator->second];
}

const std::vector<AlgorithmDescriptor>&
AlgorithmRegistry::All() const noexcept
{
    return descriptors_;
}

void AlgorithmRegistry::RebuildIndexes()
{
    indexByKey_.clear();
    latestById_.clear();
    for (std::size_t index = 0; index < descriptors_.size(); ++index)
    {
        const AlgorithmDescriptor& descriptor = descriptors_[index];
        indexByKey_[{descriptor.id.value, descriptor.version}] = index;
        latestById_[descriptor.id.value] = index;
    }
}

}
