#include "desktop_profile.hpp"

#include <algorithm>
#include <charconv>
#include <map>

namespace dillen::desktop {
namespace {

bool BoundedInteger(const std::string& text, int minimum, int maximum, int& value)
{
    const auto converted = std::from_chars(text.data(), text.data() + text.size(), value);
    return converted.ec == std::errc{} && converted.ptr == text.data() + text.size() && value >= minimum && value <= maximum;
}

}

bool DesktopProfile::Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
    const std::filesystem::path& sessionFile, std::string& message,
    const std::filesystem::path& contentRootOverride)
{
    const presentation_contract::PresentationAsset* view = nullptr;
    for (const auto& asset : assets)
        if (asset.kind == "desktop_view")
        {
            if (view) { message = "Multiple desktop_view assets"; return false; }
            view = &asset;
        }
    if (!view) { message = "No desktop_view in the declared session"; return false; }
    const auto fail = [&](const std::string& reason) { message = view->canonicalName + ": " + reason; return false; };
    const auto property = [&](const std::string& name) {
        const auto found = view->properties.find(name);
        return found == view->properties.end() ? std::string{} : found->second;
    };
    DesktopProfile candidate;
    candidate.title = property("title");
    candidate.initialDate = property("initial_date");
    candidate.dateTarget = property("initial_date_target");
    candidate.startupAction = property("startup_action");
    candidate.tickCondition = property("tick_enabled_when");
    candidate.intervalSource = property("tick_interval_source");
    candidate.statusTarget = property("status_target");
    candidate.retryAction = property("refresh_retry_action");
    candidate.recoveryAction = property("refresh_recovery_action");
    if (!candidate.retryAction.empty() && candidate.statusTarget.empty())
        return fail("refresh_retry_action requires status_target");
    if (!candidate.recoveryAction.empty() && candidate.retryAction.empty())
        return fail("refresh_recovery_action requires refresh_retry_action");
    candidate.consoleSource = property("console_input_source");
    candidate.consoleList = property("console_output_list");
    if (candidate.consoleSource.empty() != candidate.consoleList.empty())
        return fail("console_input_source and console_output_list must be declared together");
    if (!BoundedInteger(property("width"), 1, 16384, candidate.width)
        || !BoundedInteger(property("height"), 1, 16384, candidate.height) || candidate.title.empty())
        return fail("expected a title and positive framebuffer dimensions");
    if (candidate.intervalSource.empty() != candidate.tickCondition.empty())
        return fail("tick_enabled_when and tick_interval_source must be declared together");
    const auto content = std::filesystem::u8path(property("content_root"));
    const auto save = std::filesystem::u8path(property("save_directory"));
    if (content.empty() || content.has_root_path() || save.empty() || save.has_root_path()
        || std::find(save.begin(), save.end(), "..") != save.end())
        return fail("content_root and save_directory require explicit relative paths");
    std::error_code error;
    candidate.contentRoot = std::filesystem::canonical(contentRootOverride.empty()
        ? sessionFile.parent_path() / content : contentRootOverride, error);
    if (error || !std::filesystem::is_directory(candidate.contentRoot, error))
        return fail("content_root is not a directory");
    candidate.saveRoot = candidate.contentRoot / save;
    const auto pick = property("pick_action"), target = property("pick_value_target");
    if (pick.empty() != target.empty()) return fail("pick_action and pick_value_target require each other");
    if (!pick.empty()) candidate.picks.push_back({pick, {}, target, 0, {}});
    for (const auto& entry : view->content)
    {
        if (entry.key == "group" || entry.key == "journal") continue;
        if (!entry.block || (entry.key != "window" && entry.key != "key" && entry.key != "pick"))
            return fail("unrecognized desktop entry: " + entry.key);
        std::map<std::string, std::string> fields;
        for (const auto& field : entry.children)
        {
            const bool valid = field.key == "when" || (entry.key == "pick" && field.key == "accept_when")
                || (entry.key == "window" ? field.key == "name"
                : field.key == "action" || (entry.key == "pick" ? field.key == "target" : field.key == "code"));
            if (!valid || field.block || field.value.empty() || !fields.emplace(field.key, field.value).second)
                return fail("invalid or duplicate " + entry.key + "." + field.key);
        }
        if (entry.key == "window")
        {
            if (fields["name"].empty()) return fail("window name is required");
            candidate.windows.push_back({fields["name"], fields["when"]});
        }
        else
        {
            DesktopActionEntry action{fields["action"], fields["when"], fields["target"], 0, fields["accept_when"]};
            if (action.action.empty()) return fail("action is required on " + entry.key);
            if (entry.key == "pick")
            {
                if (action.target.empty()) return fail("pick target is required");
                candidate.picks.push_back(std::move(action));
            }
            else
            {
                if (!BoundedInteger(fields["code"], 1, 511, action.code)) return fail("invalid key scancode");
                candidate.keys.push_back(std::move(action));
            }
        }
    }
    if (candidate.windows.empty()) return fail("no declared GUI windows");
    *this = std::move(candidate);
    message.clear();
    return true;
}

}
