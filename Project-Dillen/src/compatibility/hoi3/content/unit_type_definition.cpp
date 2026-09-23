#include "unit_type_definition.hpp"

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


UnitTypeDefinitionId::operator bool() const noexcept
{
    return value != 0;
}

bool operator==(
    UnitTypeDefinitionId first,
    UnitTypeDefinitionId second
) noexcept
{
    return first.value == second.value;
}

bool operator!=(
    UnitTypeDefinitionId first,
    UnitTypeDefinitionId second
) noexcept
{
    return !(first == second);
}

bool operator<(
    UnitTypeDefinitionId first,
    UnitTypeDefinitionId second
) noexcept
{
    return first.value < second.value;
}

std::string NormalizeUnitTypeName(std::string_view name)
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

UnitTypeDefinitionId StableUnitTypeDefinitionId(
    std::string_view name
) noexcept
{
    return {hash_register::HashSymbol(
        "hoi3_unit_type:",
        LowerAscii(name)
    )};
}

}
