#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gui_data.hpp"
#include "presentation_asset.hpp"
#include "query_evaluator.hpp"

namespace dillen::adapter {

class GuiQueryPublisher
{
public:
    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
        const kernel::FrozenRuntimeCatalog& catalog, std::string& message);
    void Publish(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
        const std::map<std::string, runtime::QuerySubject>& subjects,
        presentation::gui::GuiDataRegistry& data, const kernel::AlgorithmExecutionPolicy& policy,
        const kernel::MechanismValue::Object& inputs = {});
    const std::map<std::string, runtime::QueryEvaluationResult>& Results() const { return results_; }
    const kernel::MechanismValue* FindValue(const std::string& query,
        std::optional<std::uint64_t> row = {}, std::string_view path = {}) const;
    bool IsCurrent(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog) const;
    bool PublishesKey(std::string_view key) const;

private:
    struct Binding
    {
        std::string name;
        std::string subject;
        kernel::CompiledQueryBinding query;
        bool listValue = false;
        std::string rowKey;
        std::map<std::string, std::string> fields;
        std::map<std::string, std::string> roles;
        struct Input { std::string name, data, list; };
        std::vector<Input> inputs;
    };
    std::vector<Binding> bindings_;
    std::map<std::string, runtime::QueryEvaluationResult> results_;
    std::vector<std::string> published_;
    std::map<std::string, presentation::gui::GuiListModel> lists_;
    std::map<std::string, std::map<std::uint64_t, kernel::MechanismValue>> rows_;
    const kernel::FrozenRuntimeCatalog* catalog_ = nullptr;
    std::uint64_t revision_ = 0, tick_ = 0;
    std::uint64_t publication_ = 0;
    const runtime::WorldQuerySnapshot* snapshot_ = nullptr;
    bool publishedWorld_ = false;
};

}
