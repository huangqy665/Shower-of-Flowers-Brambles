#include "gui_session_operations.hpp"

#include <charconv>
#include <variant>

namespace dillen::adapter {

bool GuiSessionOperations::Dispatch(const std::string& operation,
    const presentation::gui::GuiActionContext& action, std::string& message,
    const SaveWriter& writer, const SaveReader& reader, const SaveExists& exists,
    const std::function<void(const std::string&)>& progress)
{
    message.clear();
    const auto parameter = [&](const std::string& name) {
        const auto found = action.parameters.find(name);
        return found == action.parameters.end() ? std::string{} : found->second;
    };
    const auto value = [&](const std::string& name, std::string& text) {
        const auto binding = action.parameters.find(name + "_source");
        if (binding == action.parameters.end()) { text = parameter(name); return true; }
        const auto first = binding->second.find_first_not_of(" \t\r\n\f\v");
        if (first == std::string::npos) { message = "Session input source is empty: " + name; return false; }
        const auto source = binding->second.substr(first, binding->second.find_last_not_of(" \t\r\n\f\v") - first + 1);
        const auto* raw = local_.Registry()->Find(source);
        if (!raw) { message = "Session input source is missing: " + source; return false; }
        const auto* available = local_.Registry()->Find(source + ".available");
        if (available && (!std::get_if<bool>(available) || !std::get<bool>(*available)))
        { message = "Session input source is unavailable: " + source; return false; }
        if (const auto* string = std::get_if<std::string>(raw)) { text = *string; return true; }
        if (name == "paused")
        {
            if (const auto* paused = std::get_if<bool>(raw)) { text = *paused ? "yes" : "no"; return true; }
        }
        else if (name == "ticks")
        {
            if (const auto* ticks = std::get_if<std::int64_t>(raw)) { text = std::to_string(*ticks); return true; }
        }
        message = "Session input source has an invalid type: " + source;
        return false;
    };
    host::StandaloneSessionReport report;
    bool success = false;
    if (operation == "select")
    {
        std::string text;
        if (!value("date", text)) return false;
        std::optional<parser::NativeStateDate> date;
        if (action.parameters.count("date") || action.parameters.count("date_source"))
        {
            date.emplace();
            if (!parser::ParseNativeStateDate(text, *date)) { message = "Invalid selected date"; return false; }
        }
        success = session_.Select(date, report, progress);
    }
    else if (operation == "begin") success = session_.Begin(report, progress);
    else if (operation == "return") { session_.ReturnToSelection(); success = true; }
    else if (operation == "pause")
    {
        std::string paused;
        if (!value("paused", paused)) return false;
        if (paused != "yes" && paused != "no" && paused != "toggle")
        { message = "Pause requires yes, no or toggle"; return false; }
        session_.SetPaused(paused == "toggle" ? !session_.IsPaused() : paused == "yes");
        success = true;
    }
    else if (operation == "advance")
    {
        std::string text;
        if (!value("ticks", text)) return false;
        std::uint64_t ticks = 0, completed = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), ticks);
        if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || ticks > 4096)
        { message = "Advance needs an integer in [0,4096]"; return false; }
        success = session_.Advance(ticks, completed, message);
    }
    else if (operation == "save" || operation == "load")
    {
        std::string slot;
        if (!value("slot", slot)) return false;
        if (slot.empty()) { message = "Save/load requires an explicit slot"; return false; }
        const auto confirm = parameter("confirm_target"), confirmPath = parameter("confirm_path_target");
        if (operation == "save" && (!confirm.empty() || !confirmPath.empty()))
        {
            if (confirm.empty() || confirmPath.empty() || !exists)
            { message = "Guarded save requires confirmation targets and a storage existence query"; return false; }
            bool present = false;
            if (!exists(slot, present, message)) return false;
            const auto overwrite = parameter("overwrite");
            if (!overwrite.empty() && overwrite != "yes" && overwrite != "no")
            { message = "Save overwrite must be yes or no"; return false; }
            if (overwrite == "yes")
            {
                const auto* pending = local_.Registry()->Find(confirmPath);
                const auto* pendingPath = pending ? std::get_if<std::string>(pending) : nullptr;
                if (!local_.Registry()->ResolveBool(confirm) || !pendingPath || *pendingPath != slot)
                { message = "Save confirmation does not match the current slot"; return false; }
            }
            else if (present)
            {
                local_.Registry()->Set(confirm, true);
                local_.Registry()->Set(confirmPath, slot);
                message = "Save requires explicit overwrite confirmation";
                return false;
            }
        }
        std::vector<std::uint8_t> bytes;
        if (operation == "save") success = writer && session_.Save(bytes, message) && writer(slot, bytes, message);
        else success = reader && reader(slot, bytes, message) && session_.Load(bytes, message);
        if (success && operation == "save" && !confirm.empty())
        {
            local_.Registry()->Set(confirm, false);
            local_.Registry()->Set(confirmPath, std::string{});
        }
    }
    else { message = "Unknown declared session operation: " + operation; return false; }
    if (!success)
    {
        if (message.empty()) message = report.message.empty() ? "Session operation unavailable: " + operation : report.message;
        if (!report.diagnostics.empty()) message += ": " + report.diagnostics.front();
        if (!report.worldIssues.empty()) message += ": " + report.worldIssues.front().subject + ": " + report.worldIssues.front().message;
    }
    if (success && !parameter("success_target").empty())
        success = local_.SetFromText(parameter("success_target"), parameter("success_value"), "string");
    return success;
}

}
