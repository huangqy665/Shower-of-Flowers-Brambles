#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>
#include "gui_declarative_data.hpp"
#include "presentation_asset.hpp"

namespace dillen::adapter {

class GuiConsoleBinding
{
public:
    using Dispatch = std::function<bool(const presentation::gui::GuiActionContext&, std::string&)>;
    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message);
    bool Execute(const std::string& name, const std::vector<std::string>& arguments,
        presentation::gui::GuiDeclarativeDataStore& local, const Dispatch& dispatch, std::string& message) const;
    std::vector<std::string> Names() const;
    std::string Usage() const;

private:
    struct Argument { std::string name, target, type; };
    struct Command { std::string action, output, disabledBy; std::vector<Argument> arguments; };
    std::map<std::string, Command> commands_;
};

}
