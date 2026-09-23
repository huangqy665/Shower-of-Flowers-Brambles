#pragma once

#include <cstdint>
#include <string>
#include <variant>

namespace dillen::presentation::gui
{

using GuiDataValue = std::variant<
    std::monostate,
    bool,
    int64_t,
    double,
    std::string
>;

}
