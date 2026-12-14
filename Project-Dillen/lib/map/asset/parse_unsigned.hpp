#pragma once

#include <cstdint>
#include <string>

namespace dillen::presentation
{

// A decimal digit string, with a caller-chosen ceiling -- the same primitive
// three asset loaders (map_byte_raster, map_index_raster, map_mode) each
// used to duplicate: every declared Presentation asset property this layer
// reads is an unsigned decimal, but the WIDTH differs by call site (a u32
// raster dimension against 0xFFFFFFFF, a packed 24-bit colour against
// 0xFFFFFF, ...), which is why this takes the limit rather than fixing one.
//
// Empty input and a non-digit character both fail rather than partially
// parsing -- there is no sensible number to report back for either.
inline bool ParseUnsignedDecimal(
    const std::string& text,
    std::uint64_t limit,
    std::uint64_t& out
)
{
    if (text.empty())
    {
        return false;
    }
    std::uint64_t value = 0;
    for (const char character : text)
    {
        if (character < '0' || character > '9')
        {
            return false;
        }
        value = value * 10u + static_cast<std::uint64_t>(character - '0');
        if (value > limit)
        {
            return false;
        }
    }
    out = value;
    return true;
}

}
