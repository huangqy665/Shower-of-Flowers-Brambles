#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dillen_gui_bridge.h"
#include "presentation_asset.hpp"

namespace dillen::host { class DeclaredSession; }
namespace dillen::desktop { class DesktopGui; class DesktopModel; struct DesktopProfile; }
namespace dillen::map_native {

inline const char* SecondaryActionKey(const std::map<std::string, std::string>& properties,
    bool group, std::uint32_t modifiers)
{
    if ((modifiers & DILLEN_POINTER_CONTROL) && properties.count("secondary_ctrl_action"))
        return group && properties.count("secondary_ctrl_group_action") ? "secondary_ctrl_group_action" : "secondary_ctrl_action";
    if (modifiers & DILLEN_POINTER_SHIFT)
    {
        const auto* key = group ? "secondary_shift_group_action" : "secondary_shift_action";
        if (properties.count(key)) return key;
    }
    return group ? "secondary_group_action" : "secondary_action";
}

// CPU GUI state for one existing DeclaredSession. No second world or authority.
class GuiSession
{
public:
    GuiSession();
    ~GuiSession();
    GuiSession(const GuiSession&) = delete;
    GuiSession& operator=(const GuiSession&) = delete;

    void Open(host::DeclaredSession& session,
        const std::vector<presentation_contract::PresentationAsset>& locatedAssets,
        const std::filesystem::path& sessionPath, const std::filesystem::path& contentRoot,
        const std::filesystem::path& saveRootOverride = {});
    void Prepare(host::DeclaredSession& session,
        const std::vector<presentation_contract::PresentationAsset>& locatedAssets,
        const std::filesystem::path& sessionPath, const std::filesystem::path& contentRoot,
        const std::filesystem::path& saveRootOverride = {});
    void Activate();
    void SyncSelectedDate();
    bool Available() const;
    desktop::DesktopGui& Frontend();
    desktop::DesktopModel& Model();
    const desktop::DesktopProfile& Profile() const;
    const std::string& Status() const;
    void Invalidate();
    void Refresh();
    std::uint64_t DataRevision() const;
    std::optional<std::string> Mode() const;
    std::optional<std::uint32_t> SelectedSource() const;
    void SetMode(const std::string& mode);
    void SetSelectedSource(std::uint32_t source);

    void Info(dillen_gui_info& output) const;
    void Update(double elapsedSeconds, const map_host::TickDispatcher& dispatch = {});
    void Draw(std::uint32_t width, std::uint32_t height, dillen_gui_frame& output, bool refresh = true);
    void Texture(std::uint32_t textureId, dillen_gui_texture& output) const;
    void Pointer(int x, int y, std::uint32_t flags, double wheel, std::uint32_t& consumed);
    void Key(std::uint32_t key, std::uint32_t flags, std::uint32_t scancode, std::uint32_t& consumed);
    void Text(const std::string& text, bool editing, int start, int length, std::uint32_t& consumed);
    void Pick(std::uint32_t sourceId, int x, int y, std::uint32_t& consumed);
    void Action(const std::string& name);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
