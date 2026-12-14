#include "gui_resource_publisher.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <set>

namespace dillen::adapter {
namespace {

using Node = presentation_contract::PresentationAssetNode;

std::string Property(const Node& node, const std::string& key)
{
    for (const auto& child : node.children) if (child.key == key) return child.value;
    return {};
}

bool Shape(const Node& node, std::initializer_list<std::string_view> properties, std::string_view repeated)
{
    if (!node.block) return false;
    std::set<std::string> seen;
    for (const auto& child : node.children)
    {
        if (child.block && child.key == repeated) continue;
        if (child.block || !seen.insert(child.key).second
            || std::find(properties.begin(), properties.end(), child.key) == properties.end()) return false;
    }
    return true;
}

}

bool GuiResourcePublisher::Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message,
    const std::set<std::string>& views, GuiResourcePublisher* afterViews)
{
    std::vector<Binding> candidate;
    std::set<std::pair<std::string, std::string>> names;
    for (const auto& asset : assets)
    {
        if (asset.kind != "gui_resource_binding") continue;
        for (const auto& node : asset.content)
        {
            if (node.key != "resource" || !Shape(node, {"name", "list"}, "candidate"))
            { message = "invalid resource binding"; return false; }
            Binding binding{Property(node, "name"), Property(node, "list"), {}};
            if (binding.name.empty()) { message = "empty resource output"; return false; }
            for (const auto* suffix : {"", ".available", ".frames", ".x", ".y", ".message"})
                if (!names.emplace(binding.list, binding.name + suffix).second)
                { message = "duplicate resource output: " + binding.name + suffix; return false; }
            for (const auto& child : node.children)
            {
                if (child.key != "candidate") continue;
                if (!Shape(child, {"kind", "source", "value", "prefix", "suffix", "exact_frames", "min_frames", "source_leaf"}, {}))
                { message = "invalid resource candidate"; return false; }
                Candidate resource{Property(child, "kind"), Property(child, "source"), Property(child, "value"),
                    Property(child, "prefix"), Property(child, "suffix")};
                if ((resource.kind != "texture" && resource.kind != "sprite" && resource.kind != "position")
                    || resource.source.empty() == resource.value.empty())
                { message = "resource requires a texture/sprite/position kind and exactly one source/value"; return false; }
                const auto frames = [&](const char* property, std::optional<std::uint32_t>& target) {
                    const auto text = Property(child, property);
                    if (text.empty()) return true;
                    std::uint32_t value = 0;
                    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
                    if (resource.kind != "sprite" || result.ec != std::errc{} || result.ptr != text.data() + text.size() || value == 0) return false;
                    target = value;
                    return true;
                };
                const auto leaf = Property(child, "source_leaf");
                if (!frames("exact_frames", resource.exactFrames) || !frames("min_frames", resource.minimumFrames)
                    || (resource.exactFrames && resource.minimumFrames)
                    || (!leaf.empty() && leaf != "yes" && leaf != "no"))
                { message = "invalid resource frame/leaf constraint"; return false; }
                resource.sourceLeaf = leaf == "yes";
                binding.candidates.push_back(std::move(resource));
            }
            if (binding.candidates.empty()) { message = "resource requires ordered candidates"; return false; }
            candidate.push_back(std::move(binding));
        }
    }
    if (afterViews)
    {
        std::vector<Binding> before, after;
        for (auto& binding : candidate)
            (binding.list.empty() || views.count(binding.list) ? after : before).push_back(std::move(binding));
        afterViews->bindings_ = std::move(after);
        bindings_ = std::move(before);
    }
    else bindings_ = std::move(candidate);
    message.clear();
    return true;
}

void GuiResourcePublisher::Publish(presentation::gui::GuiDataRegistry& data, const Resolver& resolve) const
{
    PublishWithMetadata(data, [&](const auto& kind, const auto& name) -> std::optional<Resource> {
        const auto value = resolve ? resolve(kind, name) : std::nullopt;
        if (!value) return std::nullopt;
        return Resource{*value, {}, {}, {}};
    });
}

void GuiResourcePublisher::PublishWithMetadata(presentation::gui::GuiDataRegistry& data, const MetadataResolver& resolve) const
{
    std::map<std::string, presentation::gui::GuiListModel> lists;
    std::map<std::pair<std::string, std::string>, std::optional<Resource>> resolved;
    for (const auto& binding : bindings_)
    {
        const auto publish = [&](presentation::gui::GuiListItem* row) {
            std::optional<Resource> output;
            std::string issue;
            for (const auto& resource : binding.candidates)
            {
                std::string value = resource.value;
                if (!resource.source.empty())
                {
                    const auto flag = resource.source + ".available";
                    const auto* source = row ? row->Find(resource.source) : nullptr;
                    const auto* available = row ? row->Find(flag) : nullptr;
                    if (!source && !available)
                    {
                        source = data.Find(resource.source);
                        available = data.Find(flag);
                    }
                    if (!source || std::holds_alternative<std::monostate>(*source)
                        || (available && (!std::get_if<bool>(available) || !std::get<bool>(*available))))
                    { issue = "unavailable resource source: " + resource.source; continue; }
                    value = presentation::gui::GuiDataValueToText(*source);
                    if (value.empty()) { issue = "empty resource source: " + resource.source; continue; }
                }
                if (resource.sourceLeaf && (value.empty() || value == "." || value.find("..") != std::string::npos
                    || value.find_first_of("/\\:") != std::string::npos
                    || std::any_of(value.begin(), value.end(), [](unsigned char character) { return character < 32; })))
                { issue = "invalid resource leaf: " + resource.source; continue; }
                const auto key = std::make_pair(resource.kind, resource.prefix + value + resource.suffix);
                auto result = resolved.find(key);
                if (result == resolved.end()) result = resolved.emplace(key, resolve ? resolve(key.first, key.second) : std::nullopt).first;
                if (!result->second || result->second->name.empty())
                { issue = "unresolved " + key.first + ": " + key.second; continue; }
                const auto& metadata = *result->second;
                if ((resource.exactFrames && metadata.frames != resource.exactFrames)
                    || (resource.minimumFrames && (!metadata.frames || *metadata.frames < *resource.minimumFrames)))
                { issue = "sprite frame constraint failed: " + key.second; continue; }
                if (resource.kind == "position" && (!metadata.x || !metadata.y || !std::isfinite(*metadata.x) || !std::isfinite(*metadata.y)))
                { issue = "position lacks valid coordinates: " + key.second; continue; }
                output = metadata;
                break;
            }
            if (row)
            {
                if (output) row->fields[binding.name] = output->name;
                else row->fields.erase(binding.name);
                row->fields[binding.name + ".available"] = output.has_value();
                if (output) row->fields.erase(binding.name + ".message");
                else row->fields[binding.name + ".message"] = std::move(issue);
                row->fields.erase(binding.name + ".frames");
                row->fields.erase(binding.name + ".x");
                row->fields.erase(binding.name + ".y");
                if (output && output->frames) row->fields[binding.name + ".frames"] = static_cast<std::int64_t>(*output->frames);
                if (output && output->x) row->fields[binding.name + ".x"] = *output->x;
                if (output && output->y) row->fields[binding.name + ".y"] = *output->y;
            }
            else
            {
                if (output) data.Set(binding.name, output->name);
                else data.Remove(binding.name);
                data.Set(binding.name + ".available", output.has_value());
                if (output) data.Remove(binding.name + ".message");
                else data.Set(binding.name + ".message", std::move(issue));
                data.Remove(binding.name + ".frames");
                data.Remove(binding.name + ".x");
                data.Remove(binding.name + ".y");
                if (output && output->frames) data.Set(binding.name + ".frames", static_cast<std::int64_t>(*output->frames));
                if (output && output->x) data.Set(binding.name + ".x", *output->x);
                if (output && output->y) data.Set(binding.name + ".y", *output->y);
            }
        };
        if (binding.list.empty()) publish(nullptr);
        else
        {
            auto found = lists.find(binding.list);
            if (found == lists.end())
            {
                const auto* source = data.FindList(binding.list);
                if (!source) continue;
                found = lists.emplace(binding.list, *source).first;
            }
            for (auto& row : found->second.items) publish(&row);
        }
    }
    for (auto& [name, list] : lists)
    {
        const auto* previous = data.FindList(name);
        if (previous && previous->items != list.items) ++list.revision;
        data.SetList(name, std::move(list));
    }
}

}
