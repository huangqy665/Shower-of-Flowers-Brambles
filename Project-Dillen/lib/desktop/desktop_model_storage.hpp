#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace dillen::desktop::storage {

bool Exists(const std::filesystem::path& root, const std::string& slot, bool& present, std::string& message);
bool Read(const std::filesystem::path& root, const std::string& slot, std::vector<std::uint8_t>& bytes, std::string& message);
bool Write(const std::filesystem::path& root, const std::string& slot, const std::vector<std::uint8_t>& bytes,
    bool replace, std::string& message);

}
