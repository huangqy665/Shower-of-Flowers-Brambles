#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "gui_list_model.hpp"
#include "map_mode.hpp"
#include "presentation_asset.hpp"

namespace dillen::kernel { class FrozenRuntimeCatalog; }
namespace dillen::runtime { class WorldQuerySnapshot; }
namespace dillen::presentation { class MapEntityIndex; }
namespace dillen::presentation::gui { class GuiDataRegistry; }

namespace dillen::desktop {

struct DesktopMapBindings
{
    std::function<const kernel::MechanismValue*(const std::string&)> value;
    std::function<bool(const std::string&)> evaluate;
};

// Published map data shared by the desktop model; no renderer/window types.
struct DesktopMapProjection
{
    presentation_contract::PresentationFingerprint fingerprint;
    std::vector<std::uint32_t> palette, pattern;
    std::vector<std::uint16_t> groups;
    std::vector<std::uint8_t> visibility;
    using Icons = std::vector<presentation::MapModeIcon>;
    using IconFrames = std::unordered_map<std::string, std::unordered_map<std::uint32_t, std::uint32_t>>;
    std::shared_ptr<const Icons> icons, overlayIcons;
    std::shared_ptr<const IconFrames> overlayFrames;
    std::shared_ptr<const std::vector<std::uint32_t>> iconLevels;
    std::shared_ptr<const std::vector<std::uint8_t>> treeVariants;
};

class DesktopMapProjector
{
public:
    using Assets = std::vector<presentation_contract::PresentationAsset>;
    bool Prepare(const Assets& assets, const std::filesystem::path& contentRoot,
        std::string& message, std::vector<std::uint8_t>* sourcePayload = nullptr);
    bool BindCatalog(const kernel::FrozenRuntimeCatalog& catalog, std::string& message);
    void ClearPublication() noexcept;
    bool Bind(const Assets& assets, const std::filesystem::path& contentRoot,
        const kernel::FrozenRuntimeCatalog& catalog, std::string& message);
    std::shared_ptr<const DesktopMapProjection> Project(const runtime::WorldQuerySnapshotHandle& snapshot,
        std::string& message, std::string_view mode = {}, const presentation::gui::GuiDataRegistry* data = nullptr,
        const DesktopMapBindings& bindings = {});
    const std::vector<std::vector<std::uint32_t>>& AreaLinks() const noexcept { return links_; }
    std::uint64_t LinksRevision() const noexcept { return linksRevision_; }
    const presentation::MapEntityIndex& Identity() const noexcept { return index_; }
    const presentation::MapModeSet& Modes() const noexcept { return modes_; }
    const kernel::FrozenRuntimeCatalog* Catalog() const noexcept { return catalog_; }

private:
    presentation_contract::PresentationAsset profile_, modesAsset_;
    presentation_contract::PresentationFingerprint fingerprint_;
    presentation::MapEntityIndex index_;
    presentation::MapModeSet modes_;
    std::optional<kernel::CompiledQueryBinding> boundary_, boundaryFallback_, adjacency_;
    const kernel::FrozenRuntimeCatalog* catalog_ = nullptr;
    runtime::WorldQuerySnapshotHandle snapshot_;
    runtime::WorldQueryDependencies paletteDependencies_, groupDependencies_, linkDependencies_;
    std::vector<std::vector<std::uint32_t>> links_;
    std::uint64_t linksRevision_ = 0;
    std::optional<kernel::MechanismValue> layerSource_, visionSource_, iconSource_, frameSource_;
    std::optional<presentation::gui::GuiListModel> rows_;
    std::shared_ptr<const DesktopMapProjection> projection_;
    std::optional<std::size_t> baseMode_;
    std::string selected_;
};

std::string MapBaseMode(const presentation_contract::PresentationAsset& profile, const std::string& mode);
void ProjectMapColours(const presentation_contract::PresentationAsset& profile, const std::string& mode,
    const presentation::MapEntityIndex& index, const presentation::gui::GuiDataRegistry* data,
    std::vector<std::uint32_t>& palette, std::vector<std::uint32_t>& pattern);

std::shared_ptr<const DesktopMapProjection> BuildDesktopMapProjection(
    const std::vector<presentation_contract::PresentationAsset>& assets,
    const std::filesystem::path& contentRoot, const kernel::FrozenRuntimeCatalog& catalog,
    const runtime::WorldQuerySnapshot& published, std::string& message,
    std::string_view mode = {}, const presentation::gui::GuiDataRegistry* data = nullptr,
    const DesktopMapBindings& bindings = {});

}
