#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "presentation_asset.hpp"

namespace dillen::desktop {

struct DesktopWindowEntry
{
    std::string name, condition;
};

struct DesktopActionEntry
{
    std::string action, condition, target;
    int code = 0;
    std::string acceptCondition;
};

struct DesktopProfile
{
    std::filesystem::path contentRoot, saveRoot;
    std::string title, initialDate, dateTarget, startupAction, tickCondition, intervalSource, statusTarget;
    std::string consoleSource, consoleList, retryAction, recoveryAction;
    int width = 0, height = 0;
    std::vector<DesktopWindowEntry> windows;
    std::vector<DesktopActionEntry> picks, keys;

    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
        const std::filesystem::path& sessionFile, std::string& message,
        const std::filesystem::path& contentRootOverride = {});
};

}
