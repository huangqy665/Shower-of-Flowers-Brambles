#pragma once

#include <functional>
#include <optional>
#include <string>
#include "gui_condition_groups.hpp"
#include "gui_data.hpp"
#include "presentation_asset.hpp"

namespace dillen::adapter {

class GuiConditionBinding
{
public:
    using SourceReader = std::function<bool(const std::string&, std::string&, std::string&)>;
    bool Bind(const presentation_contract::PresentationAsset& asset,
        const SourceReader& read, std::string& message);
    std::optional<bool> Evaluate(std::string_view expression,
        const presentation::gui::GuiDataRegistry& data) const;

private:
    presentation::gui::GuiConditionGroups groups_;
    std::string subject_;
};

}
