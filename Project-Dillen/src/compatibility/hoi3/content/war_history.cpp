#include "war_history.hpp"

#include "hash_primitive.hpp"

namespace dillen::compatibility::hoi3::content {

namespace {


}

WarHistoryDefinitionId::operator bool() const noexcept
{
    return value != 0;
}

bool operator==(
    WarHistoryDefinitionId first,
    WarHistoryDefinitionId second
) noexcept
{
    return first.value == second.value;
}

bool operator!=(
    WarHistoryDefinitionId first,
    WarHistoryDefinitionId second
) noexcept
{
    return !(first == second);
}

bool operator<(
    WarHistoryDefinitionId first,
    WarHistoryDefinitionId second
) noexcept
{
    return first.value < second.value;
}

std::string NormalizeWarHistoryPath(std::string_view path)
{
    std::string normalized;
    normalized.reserve(path.size());
    bool previousSlash = false;
    for (char character : path)
    {
        if (character == '\\' || character == '/')
        {
            if (!previousSlash && !normalized.empty())
            {
                normalized.push_back('/');
            }
            previousSlash = true;
            continue;
        }
        previousSlash = false;
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
        normalized.push_back(character);
    }
    while (normalized.size() >= 2
        && normalized[0] == '.'
        && normalized[1] == '/')
    {
        normalized.erase(0, 2);
    }
    while (!normalized.empty() && normalized.back() == '/')
    {
        normalized.pop_back();
    }
    return normalized;
}

WarHistoryDefinitionId StableWarHistoryDefinitionId(
    std::string_view virtualPath
)
{
    return {hash_register::HashSymbol(
        "hoi3_war_history:",
        NormalizeWarHistoryPath(virtualPath)
    )};
}

}
