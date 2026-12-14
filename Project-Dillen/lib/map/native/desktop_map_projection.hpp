#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "presentation_asset.hpp"

namespace dillen::kernel { class FrozenRuntimeCatalog; }
namespace dillen::runtime { class WorldQuerySnapshot; }
namespace dillen::presentation { class MapEntityIndex; }
namespace dillen::presentation::gui { class GuiDataRegistry; }

namespace dillen::desktop {

// Published map data shared by the desktop model; no renderer/window types.
struct DesktopMapProjection
{
    presentation_contract::PresentationFingerprint fingerprint;
    std::vector<std::uint32_t> palette, pattern;
    std::vector<std::uint16_t> groups;
};

std::string MapBaseMode(const presentation_contract::PresentationAsset& profile, const std::string& mode);
void ProjectMapColours(const presentation_contract::PresentationAsset& profile, const std::string& mode,
    const presentation::MapEntityIndex& index, const presentation::gui::GuiDataRegistry* data,
    std::vector<std::uint32_t>& palette, std::vector<std::uint32_t>& pattern);

std::shared_ptr<const DesktopMapProjection> BuildDesktopMapProjection(
    const std::vector<presentation_contract::PresentationAsset>& assets,
    const std::filesystem::path& contentRoot, const kernel::FrozenRuntimeCatalog& catalog,
    const runtime::WorldQuerySnapshot& published, std::string& message,
    std::string_view mode = {}, const presentation::gui::GuiDataRegistry* data = nullptr);

}
