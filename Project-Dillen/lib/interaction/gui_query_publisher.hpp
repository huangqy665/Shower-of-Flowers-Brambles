#pragma once

#include <map>
#include <string>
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
        presentation::gui::GuiDataRegistry& data, const kernel::AlgorithmExecutionPolicy& policy);
    const std::map<std::string, runtime::QueryEvaluationResult>& Results() const { return results_; }

private:
    struct Binding { std::string name; std::string subject; kernel::CompiledQueryBinding query; };
    std::vector<Binding> bindings_;
    std::map<std::string, runtime::QueryEvaluationResult> results_;
    std::vector<std::string> published_;
    std::map<std::string, presentation::gui::GuiListModel> lists_;
};

}
