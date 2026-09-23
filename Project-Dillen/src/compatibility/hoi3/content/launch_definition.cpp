#include "launch_definition.hpp"

#include "hash_primitive.hpp"

namespace dillen::compatibility::hoi3::content {

namespace {

// Bookmark and Scenario used to seed the mixer with 'BOOK' and 'SCEN' rather
// than prefix a domain string -- the only two HOI3 ids that separated their
// domains at all. They separated from a basis of 1469598103934665603, which
// is the FNV offset with a DIGIT MISSING: nineteen of its twenty. Nothing
// depended on the exact basis, so nothing ever noticed.
//
// Both now carry a text domain like every other identity in the engine, off
// the one mixer with the correct basis.

std::string LowerAscii(std::string_view value)
{
    std::string normalized(value);
    for (char& character : normalized)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return normalized;
}

}

BookmarkDefinitionId::operator bool() const noexcept
{
    return value != 0;
}

bool operator==(
    BookmarkDefinitionId first,
    BookmarkDefinitionId second
) noexcept
{
    return first.value == second.value;
}

bool operator!=(
    BookmarkDefinitionId first,
    BookmarkDefinitionId second
) noexcept
{
    return !(first == second);
}

bool operator<(
    BookmarkDefinitionId first,
    BookmarkDefinitionId second
) noexcept
{
    return first.value < second.value;
}

ScenarioDefinitionId::operator bool() const noexcept
{
    return value != 0;
}

bool operator==(
    ScenarioDefinitionId first,
    ScenarioDefinitionId second
) noexcept
{
    return first.value == second.value;
}

bool operator!=(
    ScenarioDefinitionId first,
    ScenarioDefinitionId second
) noexcept
{
    return !(first == second);
}

bool operator<(
    ScenarioDefinitionId first,
    ScenarioDefinitionId second
) noexcept
{
    return first.value < second.value;
}

std::string NormalizeBookmarkKey(std::string_view key)
{
    return LowerAscii(key);
}

std::string NormalizeScenarioKey(std::string_view key)
{
    std::string normalized;
    normalized.reserve(key.size());
    bool separator = false;
    for (char character : key)
    {
        if (character == ' ' || character == '_' || character == '-')
        {
            separator = !normalized.empty();
            continue;
        }
        if (separator)
        {
            normalized.push_back('_');
            separator = false;
        }
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
        normalized.push_back(character);
    }
    return normalized;
}

BookmarkDefinitionId StableBookmarkDefinitionId(
    std::string_view key
)
{
    // An empty key stays the empty id: a bookmark nobody named is absent,
    // not a bookmark called "".
    const std::string normalized = NormalizeBookmarkKey(key);
    return {normalized.empty()
        ? 0
        : hash_register::HashSymbol("hoi3_bookmark:", normalized)};
}

ScenarioDefinitionId StableScenarioDefinitionId(
    std::string_view key
)
{
    const std::string normalized = NormalizeScenarioKey(key);
    return {normalized.empty()
        ? 0
        : hash_register::HashSymbol("hoi3_scenario:", normalized)};
}

}
