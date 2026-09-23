#include "technology_definition.hpp"

#include <string>

#include "hash_primitive.hpp"

namespace dillen::compatibility::hoi3::content {

namespace {

// Folded before hashing, not while hashing.
//
// The loop this replaces lowercased each byte on its way into the mixer,
// which works and hides what the identity actually is: the hash of a
// NORMALISED name. Separating the two makes the normalisation something a
// reader can see and a caller could reuse.
std::string LowerAscii(std::string_view value)
{
    std::string lowered(value);
    for (char& character : lowered)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return lowered;
}

}


TechnologyDefinitionId::operator bool() const noexcept
{
    return value != 0;
}

bool operator==(
    TechnologyDefinitionId first,
    TechnologyDefinitionId second
) noexcept
{
    return first.value == second.value;
}

bool operator!=(
    TechnologyDefinitionId first,
    TechnologyDefinitionId second
) noexcept
{
    return !(first == second);
}

bool operator<(
    TechnologyDefinitionId first,
    TechnologyDefinitionId second
) noexcept
{
    return first.value < second.value;
}

std::string NormalizeTechnologyName(std::string_view name)
{
    std::string normalized(name);
    for (char& character : normalized)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return normalized;
}

TechnologyDefinitionId StableTechnologyDefinitionId(
    std::string_view name
) noexcept
{
    return {hash_register::HashSymbol(
        "hoi3_technology:",
        LowerAscii(name)
    )};
}

}
