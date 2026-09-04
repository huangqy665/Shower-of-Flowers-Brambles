#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dillen::presentation {

// A minimal TGA decoder, for the terrain detail textures a corpus ships as
// .tga. Uncompressed and run-length-encoded true-colour, 24 or 32 bpp -- the
// two forms HOI3's map source uses. Colour-mapped, greyscale and 16 bpp are
// not supported, because nothing here needs them and a decoder that quietly
// half-handled them would be worse than one that says no.
//
// The result is always RGBA8, top row first, whatever the file's own byte
// order and origin were.

enum class TgaStatus
{
    Ok,
    FileMissing,
    Truncated,
    UnsupportedType,
    UnsupportedDepth,
    DimensionsInvalid
};

struct TgaImage
{
    TgaStatus status = TgaStatus::Ok;
    std::string message;

    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // width * height * 4, row 0 at the top.
    std::vector<std::uint8_t> rgba;

    explicit operator bool() const noexcept
    {
        return status == TgaStatus::Ok;
    }
};

TgaImage LoadTga(const std::string& path);

// Decodes TGA bytes already in memory -- the form a payload loader has them in.
TgaImage DecodeTga(const std::vector<std::uint8_t>& bytes);

}
