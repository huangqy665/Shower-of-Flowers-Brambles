#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dillen::presentation {

// A minimal DDS decoder, for the one form the map source ships a baked
// terrain colour in: BC2 (DXT3), no mipmaps. Nothing else is supported --
// uncompressed DDS, BC1, BC3, cubemaps and mip chains are all refused rather
// than half-handled, the same restraint the TGA decoder takes.
//
// The result is always RGBA8, top row first -- DDS stores top row first
// already, so there is no flip to reason about here.

enum class DdsStatus
{
    Ok,
    FileMissing,
    Truncated,
    NotDds,
    UnsupportedFormat,
    DimensionsInvalid
};

struct DdsImage
{
    DdsStatus status = DdsStatus::Ok;
    std::string message;

    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // width * height * 4, row 0 at the top.
    std::vector<std::uint8_t> rgba;

    explicit operator bool() const noexcept
    {
        return status == DdsStatus::Ok;
    }
};

DdsImage LoadDds(const std::string& path);

// Decodes DDS bytes already in memory.
DdsImage DecodeDds(const std::vector<std::uint8_t>& bytes);

}
