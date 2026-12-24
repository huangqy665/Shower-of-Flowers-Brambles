#pragma once

#include "session_declaration.hpp"
#include "standalone_session.hpp"

namespace dillen::host {

bool LoadSessionDeclaration(const std::filesystem::path& path,
    authoring::SessionDeclaration& declaration, StandaloneSessionConfig& config,
    StandaloneSessionReport& report);

}
