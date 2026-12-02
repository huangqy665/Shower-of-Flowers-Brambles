#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dillen::presentation {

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
