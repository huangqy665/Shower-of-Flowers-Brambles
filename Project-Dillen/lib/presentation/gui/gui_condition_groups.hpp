#pragma once

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace dillen::presentation::gui {

class GuiConditionGroups
{
public:
    bool LoadFile(const std::filesystem::path& path, std::string& message);
    bool LoadSource(std::string_view path, std::string_view bytes, std::string& message);
    bool Contains(std::string_view group) const;
    bool Matches(std::string_view group, std::string_view value) const;

private:
    std::map<std::string, std::set<std::string, std::less<>>, std::less<>> groups_;
};

}
