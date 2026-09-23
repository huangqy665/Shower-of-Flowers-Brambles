#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "algorithm_execution_policy.hpp"
#include "algorithm_program.hpp"
#include "controlled_script.hpp"
#include "mechanism_ids.hpp"
#include "runtime_capability_contract.hpp"

namespace dillen::kernel {

struct AlgorithmSemanticProgram;

enum class AlgorithmBackend
{
    Declarative,
    Script,
    Native
};

struct AlgorithmSourceOrigin
{
    std::string sourceName;
    std::string virtualPath;
    AlgorithmSourceSpan declarationSpan;
};

struct AlgorithmDescriptor
{
    AlgorithmId id;
    std::string canonicalName;
    std::uint32_t version = 0;
    AlgorithmBackend backend = AlgorithmBackend::Declarative;
    AlgorithmEntryPoint entryPoints = AlgorithmEntryPoint::None;
    bool deterministic = true;
    AlgorithmExecutionPolicy executionPolicy;
    std::vector<CapabilityRequirement> requiredCapabilities;
    AlgorithmProgramDefinition program;
    ControlledScriptProgramDefinition script;
    // Advanced authoring enters the same Semantic IR directly. Legacy
    // declarative and controlled-script programs are normalized into this
    // representation by BuildAlgorithmSemanticProgram.
    std::shared_ptr<AlgorithmSemanticProgram> semanticProgram;
    AlgorithmSourceOrigin source;
};

enum class AlgorithmRegisterResult
{
    Added,
    InvalidDescriptor,
    DuplicateVersion,
    IdCollision,
    Frozen
};

class AlgorithmRegistry
{
public:
    AlgorithmRegisterResult Register(AlgorithmDescriptor descriptor);
    void Clear();
    void Freeze();
    bool IsFrozen() const noexcept;
    std::size_t Size() const noexcept;
    const AlgorithmDescriptor* Find(
        AlgorithmId id,
        std::uint32_t version
    ) const;
    const AlgorithmDescriptor* Find(
        std::string_view canonicalName,
        std::uint32_t version
    ) const;
    const AlgorithmDescriptor* Latest(AlgorithmId id) const;
    const std::vector<AlgorithmDescriptor>& All() const noexcept;

private:
    void RebuildIndexes();

    std::vector<AlgorithmDescriptor> descriptors_;
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::size_t>
        indexByKey_;
    std::map<std::uint64_t, std::size_t> latestById_;
    bool frozen_ = false;
};

}
