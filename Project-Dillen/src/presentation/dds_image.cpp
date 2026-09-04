#include "dds_image.hpp"

#include <fstream>
#include <iterator>

namespace dillen::presentation {

namespace {

DdsImage Fail(DdsStatus status, std::string message)
{
    DdsImage image;
    image.status = status;
    image.message = std::move(message);
    return image;
}

std::uint32_t ReadU32(const std::uint8_t* at)
{
    return static_cast<std::uint32_t>(at[0])
        | (static_cast<std::uint32_t>(at[1]) << 8)
        | (static_cast<std::uint32_t>(at[2]) << 16)
        | (static_cast<std::uint32_t>(at[3]) << 24);
}

std::uint16_t ReadU16(const std::uint8_t* at)
{
    return static_cast<std::uint16_t>(
        at[0] | (static_cast<std::uint16_t>(at[1]) << 8));
}

struct Rgb
{
    std::uint8_t r;
    std::uint8_t g;
    std::uint8_t b;
};

// RGB565 to 8 bits per channel, replicating the top bits into the gap rather
// than zero-filling -- 0x1F maps to 255, not 248.
Rgb Unpack565(std::uint16_t value)
{
    const std::uint8_t r5 = static_cast<std::uint8_t>((value >> 11) & 0x1Fu);
    const std::uint8_t g6 = static_cast<std::uint8_t>((value >> 5) & 0x3Fu);
    const std::uint8_t b5 = static_cast<std::uint8_t>(value & 0x1Fu);
    return {
        static_cast<std::uint8_t>((r5 << 3) | (r5 >> 2)),
        static_cast<std::uint8_t>((g6 << 2) | (g6 >> 4)),
        static_cast<std::uint8_t>((b5 << 3) | (b5 >> 2))
    };
}

}

DdsImage DecodeDds(const std::vector<std::uint8_t>& bytes)
{
    if (bytes.size() < 128)
    {
        return Fail(DdsStatus::Truncated, "the DDS is shorter than its header");
    }
    if (bytes[0] != 'D' || bytes[1] != 'D' || bytes[2] != 'S'
        || bytes[3] != ' ')
    {
        return Fail(DdsStatus::NotDds, "missing the 'DDS ' magic");
    }
    // Header layout (all little-endian), offsets from the start of the file:
    //   12: height   16: width   28: mipMapCount
    //   80: pixel format fourCC (offset 4 within the 32-byte pixel format
    //       block that starts at 76)
    const std::uint32_t height = ReadU32(bytes.data() + 12);
    const std::uint32_t width = ReadU32(bytes.data() + 16);
    const std::uint32_t mipCount = ReadU32(bytes.data() + 28);
    const std::uint32_t pixelFormatFlags = ReadU32(bytes.data() + 80);
    const std::uint8_t* fourCc = bytes.data() + 84;
    if (width == 0 || height == 0)
    {
        return Fail(DdsStatus::DimensionsInvalid, "the DDS has no area");
    }
    // DDPF_FOURCC = 0x4, and only BC2 ("DXT3"), no mip chain: this is the one
    // form the corpus's colour map ships in, and the one thing here decodes.
    const bool isFourCc = (pixelFormatFlags & 0x4u) != 0;
    const bool isDxt3 = isFourCc && fourCc[0] == 'D' && fourCc[1] == 'X'
        && fourCc[2] == 'T' && fourCc[3] == '3';
    if (!isDxt3)
    {
        return Fail(DdsStatus::UnsupportedFormat,
            "only BC2 (DXT3) DDS is supported");
    }
    if (mipCount > 1)
    {
        return Fail(DdsStatus::UnsupportedFormat,
            "a DDS mip chain is not supported");
    }

    const std::uint32_t blocksWide = (width + 3u) / 4u;
    const std::uint32_t blocksHigh = (height + 3u) / 4u;
    const std::size_t need =
        static_cast<std::size_t>(blocksWide) * blocksHigh * 16u;
    if (bytes.size() < 128u + need)
    {
        return Fail(DdsStatus::Truncated,
            "the DDS ends before its block data");
    }

    DdsImage image;
    image.width = width;
    image.height = height;
    image.rgba.assign(static_cast<std::size_t>(width) * height * 4u, 255u);

    const std::uint8_t* block = bytes.data() + 128u;
    for (std::uint32_t by = 0; by < blocksHigh; ++by)
    {
        for (std::uint32_t bx = 0; bx < blocksWide; ++bx)
        {
            const std::uint64_t alphaBits =
                static_cast<std::uint64_t>(ReadU32(block))
                | (static_cast<std::uint64_t>(ReadU32(block + 4)) << 32);
            const std::uint16_t colour0 = ReadU16(block + 8);
            const std::uint16_t colour1 = ReadU16(block + 10);
            const std::uint32_t indices = ReadU32(block + 12);

            const Rgb c0 = Unpack565(colour0);
            const Rgb c1 = Unpack565(colour1);
            // BC2's colour block is always 4-colour interpolation -- unlike
            // BC1, there is no 1-bit-alpha 3-colour mode to branch on, because
            // this block already carries explicit alpha above.
            const Rgb palette[4] = {
                c0,
                c1,
                {
                    static_cast<std::uint8_t>((2u * c0.r + c1.r) / 3u),
                    static_cast<std::uint8_t>((2u * c0.g + c1.g) / 3u),
                    static_cast<std::uint8_t>((2u * c0.b + c1.b) / 3u)
                },
                {
                    static_cast<std::uint8_t>((c0.r + 2u * c1.r) / 3u),
                    static_cast<std::uint8_t>((c0.g + 2u * c1.g) / 3u),
                    static_cast<std::uint8_t>((c0.b + 2u * c1.b) / 3u)
                }
            };

            for (std::uint32_t row = 0; row < 4; ++row)
            {
                const std::uint32_t y = by * 4u + row;
                if (y >= height)
                {
                    continue;
                }
                for (std::uint32_t col = 0; col < 4; ++col)
                {
                    const std::uint32_t x = bx * 4u + col;
                    if (x >= width)
                    {
                        continue;
                    }
                    const std::uint32_t pixel = row * 4u + col;
                    const std::uint8_t index = static_cast<std::uint8_t>(
                        (indices >> (2u * pixel)) & 0x3u);
                    const std::uint8_t alpha4 = static_cast<std::uint8_t>(
                        (alphaBits >> (4u * pixel)) & 0xFu);
                    const std::uint8_t alpha8 = static_cast<std::uint8_t>(
                        (alpha4 << 4) | alpha4);
                    std::uint8_t* dst = image.rgba.data()
                        + (static_cast<std::size_t>(y) * width + x) * 4u;
                    dst[0] = palette[index].r;
                    dst[1] = palette[index].g;
                    dst[2] = palette[index].b;
                    dst[3] = alpha8;
                }
            }
            block += 16;
        }
    }
    return image;
}

DdsImage LoadDds(const std::string& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return Fail(DdsStatus::FileMissing, path + " could not be opened");
    }
    const std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(stream)),
        std::istreambuf_iterator<char>()
    );
    return DecodeDds(bytes);
}

}
