#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "gui_action_bridge.hpp"
#include "gui_data.hpp"

namespace dillen::presentation::gui
{

struct GuiDocument;
bool CompileGuiDataDefaults(const std::vector<GuiDocument>& documents, GuiDataRegistry& output, std::string& error);

class GuiDeclarativeDataStore
{
public:
    GuiDeclarativeDataStore();

    bool LoadFile(
        const std::filesystem::path& path,
        std::string& error
    );

    bool LoadFiles(
        const std::vector<std::filesystem::path>& paths,
        std::string& error
    );

    void Clear();

    std::shared_ptr<GuiDataRegistry> Registry() const;
    void SetRegistry(std::shared_ptr<GuiDataRegistry> registry);

    bool ApplyAction(const GuiActionContext& context);

    bool SetFromText(
        std::string_view name,
        std::string_view value,
        std::string_view type = {}
    );

private:
    std::shared_ptr<GuiDataRegistry> registry_;
    std::uint64_t nextLocalItemId_ = 1;
};

}
