#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "definition_registry.hpp"

namespace dillen::compatibility::hoi3::worldbuilder {

struct Hoi3StaticRulesOptions
{
    std::filesystem::path root;

    std::string contractPackageName = "dillen.rules.contracts";
    std::string contentPackageName = "dillen.rules.hoi3";

    std::string buildingSchemaName = "dillen.rules.building";
    std::string buildingNamePrefix = "dillen.rules.building_";
};

enum class Hoi3StaticRulesStatus
{
    Ok,
    InvalidInput,
    RootNotWritable,
    WriteFailed
};

struct Hoi3StaticRulesReport
{
    Hoi3StaticRulesStatus status = Hoi3StaticRulesStatus::Ok;
    std::string message;

    std::uint32_t buildings = 0;
    // Field values actually written. A building states only the keys it has,
    // so this is the count the Normalized Source IR carried -- if the two ever
    // disagree the projection dropped something.
    std::uint32_t buildingFields = 0;

    std::uint64_t bytes = 0;
    std::uint32_t files = 0;

    std::string contractDigest;
    std::string contentDigest;

    explicit operator bool() const noexcept
    {
        return status == Hoi3StaticRulesStatus::Ok;
    }
};

// Projects the normalized static rule tables onto Dillen static Definitions.
//
// This is memo section 4.8 step 3 and nothing beyond it: pure type tables, no
// trigger, effect or AI anywhere in the source. It writes a Contract Package
// holding the Schema and a Content Package holding one Definition per entry,
// both with their own content digest, exactly as the other emitters do.
//
// It deliberately does NOT invent defaults. A key the corpus omits is left
// absent in the Definition rather than filled from whatever the other entries
// happened to say -- `capital` is stated eight times and is `yes` every time,
// but the three buildings that omit it are not capital buildings, and a
// frequency-derived default would silently make them into some.
Hoi3StaticRulesReport EmitHoi3StaticRules(
    const content::DefinitionRegistry& definitions,
    const Hoi3StaticRulesOptions& options
);

}
