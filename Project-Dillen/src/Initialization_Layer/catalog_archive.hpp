#pragma once

#include "archive.hpp"
#include "authoring_pipeline.hpp"
#include "native_semantic_binding.hpp"

namespace dillen::initialization {

struct ScriptPreparation
{
    std::size_t workers = 1;
};

void PrepareScripts(authoring::AuthoringRuntimeData& content, std::size_t workers);
void Transfer(Archive& archive, kernel::FrozenRuntimeCatalog& catalog);
void Transfer(Archive& archive, kernel::StaticDefinitionRegistry& registry);
void Transfer(Archive& archive, source::SourceMap& mapping);
void Transfer(Archive& archive, kernel::AlgorithmSemanticExpression& value);
void Transfer(Archive& archive, kernel::AlgorithmSemanticScope& value);
void Transfer(Archive& archive, kernel::AlgorithmSemanticPredicate& value);
void Transfer(Archive& archive, kernel::AlgorithmSemanticEffectBlock& value);
void Transfer(Archive& archive, kernel::AlgorithmSemanticAggregate& value);
void Transfer(Archive& archive, kernel::AlgorithmSemanticTemplateCall& value);
void Transfer(Archive& archive, kernel::MechanismValue& value);
void Transfer(Archive& archive, authoring::AuthoringRuntimeData& content);

}
