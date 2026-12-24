#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "gui_data.hpp"
#include "presentation_asset.hpp"

namespace dillen::adapter {

class GuiTextPublisher
{
public:
    using Localizer = std::function<std::optional<std::string>(std::string_view)>;
    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message,
        const std::set<std::string>& views = {}, GuiTextPublisher* afterViews = nullptr);
    void Publish(presentation::gui::GuiDataRegistry& data, const Localizer& localize);

private:
    struct FormatVariant
    {
        presentation::gui::GuiCondition condition;
        std::vector<std::string> dependencies;
        std::optional<int> precision;
        std::optional<std::string> prefix, suffix, text;
    };
    struct Format
    {
        std::string name, source, prefix, suffix;
        int precision = 0;
        bool truncate = false;
        std::vector<FormatVariant> variants;
        std::string list, prefixSource, suffixSource;
        bool roman = false;
        bool general = false;
        bool preciseInteger = true;
        double divisor = 1.0;
        std::string divisorSource;
    };
    struct Text
    {
        std::string name, key;
        std::map<std::string, std::string> tokens;
        std::string list, keySource;
        std::string fallbackSource, noTokenSource;
        bool keyEchoMissing = false, firstTokenOnly = false;
        bool templateSource = false;
    };
    struct Join
    {
        std::string name, separator;
        std::vector<std::string> parts;
        std::vector<bool> optionalParts;
        std::string list;
        std::string sourceList, field, matchField;
        std::optional<presentation::gui::GuiCondition> condition;
        std::vector<std::string> dependencies;
        std::size_t limit = 0;
    };
    using Binding = std::variant<Format, Text, Join>;
    std::shared_ptr<const std::vector<Binding>> bindings_ = std::make_shared<const std::vector<Binding>>();
    std::vector<std::string> published_;
    std::map<std::string, std::set<std::string>> publishedRows_;
};

}
