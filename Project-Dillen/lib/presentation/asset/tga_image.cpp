#include "tga_image.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <limits>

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

    const bool indexed = imageType == 1 || imageType == 9;
    const bool greyscale = imageType == 3 || imageType == 11;
    const bool rle = imageType == 9 || imageType == 10 || imageType == 11;
    if ((!indexed && !greyscale && imageType != 2 && imageType != 10) || colourMapType != (indexed ? 1 : 0))
    {
        return Fail(TgaStatus::UnsupportedType, "unsupported TGA image or palette type");
    }
    if (indexed ? (depth != 8 && depth != 16) || (bytes[7] != 24 && bytes[7] != 32)
        : greyscale ? depth != 8 : (depth != 24 && depth != 32))
    {
        return Fail(TgaStatus::UnsupportedDepth, "unsupported TGA pixel or palette depth");
    }
    if (width == 0 || height == 0)
    {
        return Fail(TgaStatus::DimensionsInvalid, "the TGA has no area");
    }

    const std::size_t channels = depth / 8;
    const std::size_t pixels =
        static_cast<std::size_t>(width) * height;
    std::size_t cursor = 18u + idLength;
    const std::size_t paletteOffset = cursor;
    const unsigned firstEntry = bytes[3] | (static_cast<unsigned>(bytes[4]) << 8);
    const unsigned entryCount = bytes[5] | (static_cast<unsigned>(bytes[6]) << 8);
    const std::size_t colourChannels = indexed ? bytes[7] / 8 : channels;
    if (indexed) cursor += entryCount * colourChannels;
    const std::size_t minBytes = rle ? ((pixels + 127) / 128) * (channels + 1) : pixels * channels;
    if ((indexed && !entryCount) || pixels > std::numeric_limits<std::size_t>::max() / 4 ||
        cursor > bytes.size() || minBytes > bytes.size() - cursor)
        return Fail(TgaStatus::Truncated, "incomplete TGA palette or pixel stream");
    std::vector<std::uint8_t> raw(pixels * channels);
    if (!rle)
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
            const auto sourceColumn = (descriptor & 0x10u) ? width - 1 - x : x;
            const auto* sample = in + static_cast<std::size_t>(sourceColumn) * channels;
            if (indexed)
            {
                const unsigned index = sample[0] | (channels == 2 ? static_cast<unsigned>(sample[1]) << 8 : 0u);
                if (index < firstEntry || index - firstEntry >= entryCount)
                    return Fail(TgaStatus::Truncated, "TGA references a missing palette entry");
                sample = bytes.data() + paletteOffset + (index - firstEntry) * colourChannels;
            }
            dst[x * 4u + 0] = greyscale ? sample[0] : sample[2];
            dst[x * 4u + 1] = greyscale ? sample[0] : sample[1];
            dst[x * 4u + 2] = sample[0];
            dst[x * 4u + 3] = colourChannels == 4 ? sample[3] : 255u;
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
