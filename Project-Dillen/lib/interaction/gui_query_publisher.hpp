#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "algorithm_execution_budget.hpp"
#include "gui_data.hpp"
#include "presentation_asset.hpp"
#include "query_evaluator.hpp"
#include "static_definition_registry.hpp"

namespace dillen::adapter {

class GuiQueryPublisher
{
public:
    using SubjectMap = std::map<std::string, runtime::SemanticScopeSubject>;
    struct QueryProfile
    {
        std::uint64_t elapsedMicroseconds = 0, evaluationMicroseconds = 0, projectionMicroseconds = 0;
        std::uint64_t instructionsConsumed = 0;
        bool subject = false, evaluated = false, cacheHit = false;
    };
    class BatchBudget
    {
    public:
        explicit BatchBudget(const kernel::AlgorithmExecutionPolicy& policy,
            std::optional<std::uint32_t> bindingLimit = {}, bool measure = false)
            : policy_(policy), total_(policy), bindingLimit_(bindingLimit), measure_(measure) {}
        const std::string& FirstFailure() const { return firstFailure_; }

    private:
        friend class GuiQueryPublisher;
        struct Cost { std::uint64_t total = 0, peak = 0, calls = 0; bool subject = false; };
        kernel::AlgorithmExecutionPolicy policy_;
        runtime::AlgorithmExecutionBudget total_;
        std::optional<std::uint32_t> bindingLimit_;
        bool measure_;
        std::map<std::string, Cost> costs_;
        std::string firstFailure_;
        void Record(const std::string& name, bool subject, const runtime::QueryEvaluationResult& result,
            const runtime::AlgorithmExecutionBudget& budget, std::uint64_t prior);
    };
    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
        const kernel::FrozenRuntimeCatalog& catalog, std::string& message);
    void Publish(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
        const std::map<std::string, runtime::QuerySubject>& subjects,
        presentation::gui::GuiDataRegistry& data, const kernel::AlgorithmExecutionPolicy& policy,
        const kernel::MechanismValue::Object& inputs = {},
        const kernel::StaticDefinitionRegistry* definitions = nullptr,
        const std::set<std::string>* selectedAssets = nullptr);
    void Publish(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
        const std::map<std::string, runtime::QuerySubject>& subjects,
        presentation::gui::GuiDataRegistry& data, BatchBudget& batch,
        const kernel::MechanismValue::Object& inputs = {},
        const kernel::StaticDefinitionRegistry* definitions = nullptr,
        const std::set<std::string>* selectedAssets = nullptr);
    void ClearPublication(presentation::gui::GuiDataRegistry& data);
    bool WithTemporaryPublication(std::function<bool()> callback);
    const std::map<std::string, runtime::QueryEvaluationResult>& Results() const { return results_; }
    const std::map<std::string, QueryProfile>& Profiles() const { return profiles_; }
    const SubjectMap& Subjects() const { return subjects_; }
    const std::map<std::string, runtime::QueryEvaluationResult>& SubjectResults() const { return subjectResults_; }
    bool HasSubjectBinding(std::string_view name) const;
    const kernel::MechanismValue* FindValue(const std::string& query,
        std::optional<std::uint64_t> row = {}, std::string_view path = {}) const;
    bool IsCurrent(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog) const;
    bool PublishesKey(std::string_view key) const;

private:
    struct CachedEvaluation
    {
        runtime::QuerySubject subject;
        std::vector<std::optional<std::vector<kernel::MechanismReference>>> roles;
        kernel::MechanismValue::Object inputs;
        runtime::QueryEvaluationResult result;
        std::uint32_t instructionsConsumed = 0;
    };
    struct Binding
    {
        std::string name;
        std::string subject;
        kernel::CompiledQueryBinding query;
        std::string asset;
        bool listValue = false;
        std::string rowKey;
        std::map<std::string, std::string> fields;
        std::map<std::string, std::string> definitionSources;
        std::map<std::string, std::string> roles;
        struct Input { std::string name, data, list; bool projected = false; };
        std::vector<Input> inputs;
        std::optional<CachedEvaluation> evaluation;
    };
    struct SubjectCandidate
    {
        std::string query, field, rowSource, source;
        std::size_t queryIndex = 0;
    };
    struct SubjectBinding
    {
        std::string name;
        std::vector<SubjectCandidate> candidates;
    };
    struct PublicationStep
    {
        bool subject = false;
        std::size_t index = 0;
    };
    struct Invalidation
    {
        std::optional<presentation::gui::GuiDataValue> value;
        bool list = false;
    };
    using Invalidations = std::map<std::string, Invalidation>;
    static void ResetValues(const Invalidations& resets, presentation::gui::GuiDataRegistry& data);
    void ClearEvaluations();
    void ReportProfile(std::uint64_t elapsedMicroseconds) const;
    std::vector<Binding> bindings_;
    std::vector<SubjectBinding> subjectBindings_;
    std::map<std::string, std::size_t> subjectNames_;
    std::vector<PublicationStep> publicationOrder_;
    std::vector<std::vector<std::size_t>> subjectDependencies_;
    std::map<std::string, std::string> outputNames_;
    SubjectMap subjects_;
    std::map<std::string, runtime::QueryEvaluationResult> subjectResults_;
    Invalidations invalidations_;
    std::map<std::string, Invalidations> contextInvalidations_;
    std::map<std::string, runtime::QueryEvaluationResult> results_;
    std::map<std::string, QueryProfile> profiles_;
    std::vector<std::string> published_;
    std::map<std::string, presentation::gui::GuiListModel> lists_;
    std::map<std::string, std::map<std::uint64_t, kernel::MechanismValue>> rows_;
    const kernel::FrozenRuntimeCatalog* catalog_ = nullptr;
    std::uint64_t revision_ = 0, tick_ = 0;
    std::uint64_t publication_ = 0;
    const runtime::WorldQuerySnapshot* snapshot_ = nullptr;
    std::shared_ptr<const runtime::WorldQuerySnapshot> snapshotGuard_;
    bool publishedWorld_ = false;
    bool temporaryPublication_ = false;
};

}
