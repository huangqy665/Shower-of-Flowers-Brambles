#include "gui_condition_binding.hpp"

namespace dillen::adapter {

bool GuiConditionBinding::Bind(const presentation_contract::PresentationAsset& asset,
    const SourceReader& read, std::string& message)
{
    if (asset.kind != "gui_condition_groups" || asset.properties.size() != 2
        || !asset.properties.count("source") || !asset.properties.count("subject_source")
        || asset.properties.at("source").empty() || asset.properties.at("subject_source").empty()
        || !asset.content.empty() || !read)
    { message = "Condition groups require a source reader and explicit source/subject_source"; return false; }
    presentation::gui::GuiConditionGroups candidate;
    std::string bytes;
    if (!read(asset.properties.at("source"), bytes, message)
        || !candidate.LoadSource(asset.properties.at("source"), bytes, message)) return false;
    groups_ = std::move(candidate);
    subject_ = asset.properties.at("subject_source");
    return true;
}

std::optional<bool> GuiConditionBinding::Evaluate(std::string_view expression,
    const presentation::gui::GuiDataRegistry& data) const
{
    if (!groups_.Contains(expression)) return std::nullopt;
    const auto* raw = data.Find(subject_);
    const auto* available = data.Find(subject_ + ".available");
    const auto* subject = raw ? std::get_if<std::string>(raw) : nullptr;
    return subject && (!available || presentation::gui::GuiDataValueToBool(*available))
        && groups_.Matches(expression, *subject);
}

}
