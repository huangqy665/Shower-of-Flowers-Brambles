#pragma once

#include <string>

#include "standalone_session.hpp"

namespace dillen::initialization {

std::string InputFingerprint(const host::StandaloneSessionConfig& config);

}
