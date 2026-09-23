#include "order_of_battle_definition.hpp"

#include "hash_primitive.hpp"

namespace dillen::compatibility::hoi3::content {

namespace {


}

OrderOfBattleDefinitionId::operator bool() const noexcept
{
    return value != 0;
}

bool operator==(
    OrderOfBattleDefinitionId first,
    OrderOfBattleDefinitionId second
) noexcept
{
    return first.value == second.value;
}

bool operator!=(
    OrderOfBattleDefinitionId first,
    OrderOfBattleDefinitionId second
) noexcept
{
    return !(first == second);
}

bool operator<(
    OrderOfBattleDefinitionId first,
    OrderOfBattleDefinitionId second
) noexcept
{
    return first.value < second.value;
}

std::string NormalizeOrderOfBattlePath(std::string_view path)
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
    if (!normalized.empty() && normalized.back() == '/')
    {
        normalized.pop_back();
    }
    return normalized;
}

OrderOfBattleDefinitionId StableOrderOfBattleDefinitionId(
    std::string_view virtualPath
)
{
    return {hash_register::HashSymbol(
        "hoi3_order_of_battle:",
        NormalizeOrderOfBattlePath(virtualPath)
    )};
}

}
