#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gui_action_bridge.hpp"
#include "gui_resource_publisher.hpp"

namespace dillen::host { class DeclaredSession; }
namespace dillen::kernel { struct MechanismValue; }
namespace dillen::presentation { class GuiAssetCatalog; }

namespace dillen::desktop {

struct DesktopMapProjection;

class DesktopModel
{
public:
    using ResourceResolver = std::function<std::optional<adapter::GuiResourcePublisher::Resource>(std::string_view, std::string_view)>;
    using HostOperation = std::function<bool(const std::string&, const presentation::gui::GuiActionContext&, std::string&)>;

    DesktopModel();
    ~DesktopModel();
    DesktopModel(const DesktopModel&) = delete;
    DesktopModel& operator=(const DesktopModel&) = delete;

    void SetResourceResolver(ResourceResolver resolver);
    void SetHostOperation(HostOperation operation);
    // A native map host already publishes its cached identity/mode projection.
    // Disable the duplicate desktop-only projection while retaining GUI data.
    void SetMapProjectionEnabled(bool enabled);
    bool Bind(host::DeclaredSession& session, const presentation::GuiAssetCatalog& catalog,
        const std::filesystem::path& contentRoot, const std::filesystem::path& saveRoot, std::string& message);
    bool Refresh(std::string& message);
    bool Dispatch(const presentation::gui::GuiActionContext& action, std::string& message);
    bool Advance(std::uint64_t ticks, std::string& message);
    bool ExecuteConsole(const std::string& name, const std::vector<std::string>& arguments, std::string& message);
    presentation::gui::GuiDataRegistry& Data();
    const kernel::MechanismValue* PublishedValue(const std::string& query, std::string_view path = {}) const;
    std::string Localize(std::string_view key) const;
    bool Evaluate(std::string_view expression, const presentation::gui::GuiDataRegistry& data) const;
    bool QuitRequested() const;
    std::uint64_t LastSuccessfulWorld() const;
    std::shared_ptr<const DesktopMapProjection> MapProjection() const;

private:
    struct ReadOnly;
    struct Impl;
    std::shared_ptr<const ReadOnly> readOnly_;
    std::unique_ptr<Impl> impl_;
    ResourceResolver resources_;
    HostOperation host_;
    bool projectMap_ = true;
};

}
