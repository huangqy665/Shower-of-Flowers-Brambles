#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gui_data.hpp"
#include "presentation_asset.hpp"

namespace dillen::adapter {

class GuiTextPublisher
{
public:
    using Localizer = std::function<std::optional<std::string>(std::string_view)>;
    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message);
    void Publish(presentation::gui::GuiDataRegistry& data, const Localizer& localize);

private:
    struct Format
    {
        std::string name, source, prefix, suffix;
        int precision = 0;
        bool truncate = false;
    };
    struct Text
    {
        std::string name, key;
        std::map<std::string, std::string> tokens;
    };
    std::vector<Format> formats_;
    std::vector<Text> texts_;
    std::vector<std::string> published_;
};

}
