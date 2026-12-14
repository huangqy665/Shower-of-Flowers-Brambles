#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace dillen::host {
std::vector<std::string> TokenizeConsoleLine(std::string_view line, bool& valid);
}
