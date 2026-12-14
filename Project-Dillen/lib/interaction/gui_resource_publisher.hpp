#pragma once

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "gui_data.hpp"
#include "presentation_asset.hpp"

namespace dillen::adapter {

class GuiResourcePublisher
{
public:
    using Resolver = std::function<std::optional<std::string>(const std::string&, const std::string&)>;
    struct Resource
    {
        std::string name;
        std::optional<std::uint32_t> frames;
        std::optional<double> x, y;
    };
    using MetadataResolver = std::function<std::optional<Resource>(const std::string&, const std::string&)>;
    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message,
        const std::set<std::string>& views = {}, GuiResourcePublisher* afterViews = nullptr);
    void Publish(presentation::gui::GuiDataRegistry& data, const Resolver& resolve) const;
    void PublishWithMetadata(presentation::gui::GuiDataRegistry& data, const MetadataResolver& resolve) const;

private:
    struct Candidate
    {
        std::string kind, source, value, prefix, suffix;
        std::optional<std::uint32_t> exactFrames, minimumFrames;
        bool sourceLeaf = false;
    };
    struct Binding { std::string name, list; std::vector<Candidate> candidates; };
    std::vector<Binding> bindings_;
};

}
