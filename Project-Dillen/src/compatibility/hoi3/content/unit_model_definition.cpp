#include "unit_model_definition.hpp"

#include <string>

#include "hash_primitive.hpp"

namespace dillen::compatibility::hoi3::content {

namespace {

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

UnitModelDefinitionId::operator bool() const noexcept
{
    return value != 0;
}

bool operator==(
    UnitModelDefinitionId first,
    UnitModelDefinitionId second
) noexcept
{
    return first.value == second.value;
}

bool operator!=(
    UnitModelDefinitionId first,
    UnitModelDefinitionId second
) noexcept
{
    return !(first == second);
}

bool operator<(
    UnitModelDefinitionId first,
    UnitModelDefinitionId second
) noexcept
{
    return first.value < second.value;
}

UnitModelDefinitionId StableUnitModelDefinitionId(
    CountryDefinitionId country,
    std::string_view unitTypeName,
    int modelIndex
) noexcept
{
    // The one composite identity on the import side, and the only one whose
    // shape has to be preserved byte for byte rather than simply domained:
    // country, then the lowercased type name, then a separator, then the
    // index. The separator is load-bearing -- without it ("inf", 12) and
    // ("inf1", 2) would mix the same bytes in the same order.
    std::uint64_t value = hash_register::MixBytes(
        hash_register::kFnvOffset,
        "hoi3_unit_model:"
    );
    for (int shift = 0; shift < 32; shift += 8)
    {
        value = hash_register::MixByte(
            value,
            static_cast<unsigned char>((country.value >> shift) & 0xFFU)
        );
    }
    value = hash_register::MixBytes(value, LowerAscii(unitTypeName));
    value = hash_register::MixByte(value, 0);
    const std::uint32_t index = static_cast<std::uint32_t>(modelIndex);
    for (int shift = 0; shift < 32; shift += 8)
    {
        value = hash_register::MixByte(
            value,
            static_cast<unsigned char>((index >> shift) & 0xFFU)
        );
    }
    // The zero guard these nine never had.
    return {hash_register::Finish(value)};
}

}
