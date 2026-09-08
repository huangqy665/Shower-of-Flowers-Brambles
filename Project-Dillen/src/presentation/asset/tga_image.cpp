#include "tga_image.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace dillen::presentation {

namespace {

TgaImage Fail(TgaStatus status, std::string message)
{
    TgaImage image;
    image.status = status;
    image.message = std::move(message);
    return image;
}

}

TgaImage DecodeTga(const std::vector<std::uint8_t>& bytes)
{
    if (bytes.size() < 18)
    {
        return Fail(TgaStatus::Truncated, "the TGA is shorter than its header");
    }
    const std::uint8_t idLength = bytes[0];
    const std::uint8_t colourMapType = bytes[1];
    const std::uint8_t imageType = bytes[2];
    const std::uint32_t width =
        static_cast<std::uint32_t>(bytes[12])
        | (static_cast<std::uint32_t>(bytes[13]) << 8);
    const std::uint32_t height =
        static_cast<std::uint32_t>(bytes[14])
        | (static_cast<std::uint32_t>(bytes[15]) << 8);
    const std::uint8_t depth = bytes[16];
    const std::uint8_t descriptor = bytes[17];

    if (colourMapType != 0 || (imageType != 2 && imageType != 10))
    {
        return Fail(TgaStatus::UnsupportedType,
            "only uncompressed and RLE true-colour TGA is supported");
    }
    if (depth != 24 && depth != 32)
    {
        return Fail(TgaStatus::UnsupportedDepth,
            "only 24- and 32-bit TGA is supported");
    }
    if (width == 0 || height == 0)
    {
        return Fail(TgaStatus::DimensionsInvalid, "the TGA has no area");
    }

    const std::size_t channels = depth / 8;
    const std::size_t pixels =
        static_cast<std::size_t>(width) * height;
    std::size_t cursor = 18u + idLength;

    // Decode into BGRA-order scanlines in file order, then reorder to RGBA
    // top-down at the end. `descriptor` bit 5 is "top row first".
    std::vector<std::uint8_t> raw(pixels * channels);
    if (imageType == 2)
    {
        if (bytes.size() < cursor + raw.size())
        {
            return Fail(TgaStatus::Truncated,
                "the TGA ends before its pixel data");
        }
        std::copy(bytes.begin() + static_cast<std::ptrdiff_t>(cursor),
                  bytes.begin()
                      + static_cast<std::ptrdiff_t>(cursor + raw.size()),
                  raw.begin());
    }
    else
    {
        // RLE: each packet is a 1-byte header then 1 pixel (raw) or a repeat
        // count (run). High bit set => run.
        std::size_t out = 0;
        while (out < raw.size())
        {
            if (cursor >= bytes.size())
            {
                return Fail(TgaStatus::Truncated,
                    "the RLE stream ends mid-image");
            }
            const std::uint8_t packet = bytes[cursor++];
            const std::size_t count =
                static_cast<std::size_t>(packet & 0x7F) + 1;
            if ((packet & 0x80) != 0)
            {
                if (cursor + channels > bytes.size()
                    || out + count * channels > raw.size())
                {
                    return Fail(TgaStatus::Truncated,
                        "an RLE run overruns the image");
                }
                for (std::size_t at = 0; at < count; ++at)
                {
                    for (std::size_t c = 0; c < channels; ++c)
                    {
                        raw[out++] = bytes[cursor + c];
                    }
                }
                cursor += channels;
            }
            else
            {
                if (cursor + count * channels > bytes.size()
                    || out + count * channels > raw.size())
                {
                    return Fail(TgaStatus::Truncated,
                        "an RLE literal run overruns the image");
                }
                for (std::size_t at = 0; at < count * channels; ++at)
                {
                    raw[out++] = bytes[cursor++];
                }
            }
        }
    }

    const bool topDown = (descriptor & 0x20) != 0;
    TgaImage image;
    image.width = width;
    image.height = height;
    image.rgba.assign(pixels * 4u, 255u);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        const std::uint32_t sourceRow = topDown ? y : (height - 1 - y);
        const std::uint8_t* in =
            raw.data() + static_cast<std::size_t>(sourceRow) * width * channels;
        std::uint8_t* dst =
            image.rgba.data() + static_cast<std::size_t>(y) * width * 4u;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::uint8_t* p = in + static_cast<std::size_t>(x) * channels;
            dst[x * 4u + 0] = p[2];  // R <- B
            dst[x * 4u + 1] = p[1];  // G
            dst[x * 4u + 2] = p[0];  // B <- R
            dst[x * 4u + 3] = channels == 4 ? p[3] : 255u;
        }
    }
    return image;
}

TgaImage LoadTga(const std::string& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return Fail(TgaStatus::FileMissing, path + " could not be opened");
    }
    const std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(stream)),
        std::istreambuf_iterator<char>()
    );
    return DecodeTga(bytes);
}

}
