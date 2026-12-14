#pragma once

#include "declared_session.hpp"
#include "gui_command_router.hpp"

namespace dillen::adapter {

class GuiSessionOperations
{
public:
    using SaveWriter = std::function<bool(const std::string&, const std::vector<std::uint8_t>&, std::string&)>;
    using SaveReader = std::function<bool(const std::string&, std::vector<std::uint8_t>&, std::string&)>;
    using SaveExists = std::function<bool(const std::string&, bool&, std::string&)>;

    GuiSessionOperations(host::DeclaredSession& session, presentation::gui::GuiDeclarativeDataStore& local)
        : session_(session), local_(local) {}
    bool Dispatch(const std::string& operation, const presentation::gui::GuiActionContext& action,
        std::string& message, const SaveWriter& writer = {}, const SaveReader& reader = {},
        const SaveExists& exists = {}, const std::function<void(const std::string&)>& progress = {});

private:
    host::DeclaredSession& session_;
    presentation::gui::GuiDeclarativeDataStore& local_;
};

}
