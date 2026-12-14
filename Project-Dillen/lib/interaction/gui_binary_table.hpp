#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "gui_data.hpp"
#include "presentation_asset.hpp"

namespace dillen::adapter {

class GuiBinaryTable
{
public:
    using SourceReader = std::function<bool(const std::string&, std::size_t, std::string&, std::string&)>;
    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
        const SourceReader& read, std::string& message);
    void Publish(presentation::gui::GuiDataRegistry& data) const;

private:
    struct Field { std::string name; std::size_t offset = 0; };
    struct Group { std::size_t offset = 0, count = 0; };
    struct Table
    {
        std::string name, input, bytes;
        std::size_t stride = 0, maxRows = 0;
        std::vector<Field> fields;
        std::vector<Group> groups;
    };
    std::vector<Table> tables_;
};

}
