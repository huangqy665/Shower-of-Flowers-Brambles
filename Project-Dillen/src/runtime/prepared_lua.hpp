#pragma once

#include "frozen_runtime_catalog.hpp"

namespace dillen::runtime {

std::shared_ptr<const kernel::PreparedScriptLibrary> PrepareLua(
    const std::map<std::string, std::string>& modules,
    const std::vector<std::string>& requiredEntries, std::size_t workers);

}
