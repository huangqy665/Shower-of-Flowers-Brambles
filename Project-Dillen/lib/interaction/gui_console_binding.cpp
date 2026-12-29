#include "gui_console_binding.hpp"
#include "native_source_layout.hpp"

#include <algorithm>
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

bool GuiConsoleBinding::Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message)
{
    std::map<std::string, Command> commands;
    for (const auto& asset : assets)
    {
        if (asset.kind != "gui_console_binding") continue;
        for (const auto& node : asset.content)
        {
            if (node.key != "command" || !Shape(node, {"name", "action", "output_source", "disabled_by"}, "argument"))
            { message = "invalid console command declaration"; return false; }
            const auto name = Property(node, "name");
            Command command{Property(node, "action"), Property(node, "output_source"), Property(node, "disabled_by"), {}};
            if (name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos
                || command.action.empty() == command.output.empty())
            { message = "console command requires a lowercase identity and one action/output_source"; return false; }
            std::set<std::string> names, targets;
            for (const auto& argument : node.children)
            {
                if (argument.key != "argument") continue;
                Argument value{Property(argument, "name"), Property(argument, "target"), Property(argument, "type")};
                if (!Shape(argument, {"name", "target", "type"}, {}) || value.name.empty() || value.target.empty()
                    || !names.insert(value.name).second || !targets.insert(value.target).second
                    || (value.type != "string" && value.type != "integer" && value.type != "number" && value.type != "bool" && value.type != "date")
                    || command.arguments.size() == 32)
                { message = "invalid console argument binding"; return false; }
                command.arguments.push_back(std::move(value));
            }
            if (!commands.emplace(name, std::move(command)).second)
            { message = "duplicate console command: " + name; return false; }
        }
    }
    commands_ = std::move(commands);
    message.clear();
    return true;
}

bool GuiConsoleBinding::Execute(const std::string& name, const std::vector<std::string>& arguments,
    presentation::gui::GuiDeclarativeDataStore& local, const Dispatch& dispatch, std::string& message) const
{
    const auto found = commands_.find(name);
    if (found == commands_.end()) { message = "unknown declared console command: " + name; return false; }
    const auto& command = found->second;
    if (arguments.size() != command.arguments.size()) { message = "console argument count differs from declaration"; return false; }
    if (!command.disabledBy.empty())
    {
        const auto* disabled = local.Registry()->Find(command.disabledBy);
        if (!disabled || !std::holds_alternative<bool>(*disabled) || std::get<bool>(*disabled))
        { message = "console command unavailable: " + name; return false; }
    }
    presentation::gui::GuiDeclarativeDataStore staged;
    staged.SetRegistry(std::make_shared<presentation::gui::GuiDataRegistry>(*local.Registry()));
    for (std::size_t index = 0; index < arguments.size(); ++index)
    {
        const auto& schema = command.arguments[index];
        if (schema.type == "date")
        {
            parser::NativeStateDate date;
            if (arguments[index].size() > 4096 || !parser::ParseNativeStateDate(arguments[index], date))
            { message = "invalid console date: " + schema.name; return false; }
            staged.Registry()->Set(schema.target, std::to_string(date.year) + "." +
                std::to_string(date.month) + "." + std::to_string(date.day));
        }
        else if (arguments[index].size() > 4096 || !staged.SetFromText(schema.target, arguments[index], schema.type))
        { message = "invalid console argument: " + schema.name; return false; }
    }
    if (!command.action.empty() && !dispatch) { message = "console action dispatcher is unavailable"; return false; }
    for (const auto& schema : command.arguments) local.Registry()->Set(schema.target, *staged.Registry()->Find(schema.target));
    if (!command.output.empty())
    {
        const auto* output = local.Registry()->Find(command.output);
        const auto* available = local.Registry()->Find(command.output + ".available");
        if (!output || (available && !presentation::gui::GuiDataValueToBool(*available)))
        { message = "console output is unavailable: " + command.output; return false; }
        message = presentation::gui::GuiDataValueToText(*output);
        return true;
    }
    presentation::gui::GuiActionContext action;
    action.action = command.action;
    action.phase = "click";
    action.windowName = "console";
    return dispatch(action, message);
}

std::vector<std::string> GuiConsoleBinding::Names() const
{
    std::vector<std::string> names;
    for (const auto& entry : commands_) names.push_back(entry.first);
    return names;
}

std::string GuiConsoleBinding::Usage() const
{
    std::string output;
    for (const auto& entry : commands_)
    {
        if (!output.empty()) output += '\n';
        output += entry.first;
        for (const auto& argument : entry.second.arguments) output += " <" + argument.name + ">";
    }
    return output;
}

}
