#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dillen::host { class StandaloneSession; }
namespace dillen::runtime { class WorldQuerySnapshot; }
namespace dillen::kernel { class FrozenRuntimeCatalog; }
namespace dillen::presentation_contract { struct PresentationAsset; }

namespace dillen::map_native {

class MapTextLayer
{
public:
    MapTextLayer();
    ~MapTextLayer();
    MapTextLayer(MapTextLayer&&) noexcept;
    MapTextLayer& operator=(MapTextLayer&&) noexcept;

    void Bind(const std::vector<presentation_contract::PresentationAsset>& assets, host::StandaloneSession& session);
    void Publish(host::StandaloneSession& session,
        const std::function<std::string(std::string_view)>& localize);
    double Opacity(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
        double distance, std::int64_t nowMs);

    std::vector<std::pair<std::uint32_t, std::string>> labels;
    std::string font, fallbackFont;
    int pixels = 0, padding = 0, maxLabels = 0;
    double minimumDistance = 0, maximumDistance = 0;
    int placeholderX = -1, placeholderY = -1;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
