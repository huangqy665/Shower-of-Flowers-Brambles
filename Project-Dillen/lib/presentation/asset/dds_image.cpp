#include "dds_image.hpp"

#include <algorithm>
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

// Which block codec a fourCC names. The three differ only in how alpha is
// stored and, for BC1, in whether the colour block has a transparent slot --
// so they share one loop rather than three that could drift apart.
enum class BlockFormat
{
    Bc1,
    Bc2,
    Bc3
};

std::uint32_t BlockBytes(BlockFormat format)
{
    // BC1 packs a 4x4 block into 8 bytes; BC2 and BC3 prepend 8 bytes of alpha.
    return format == BlockFormat::Bc1 ? 8u : 16u;
}

// One channel's worth of mask, turned into a shift and a scale.
//
// An uncompressed DDS describes its channels by bit mask, not by a named
// layout, so B8G8R8A8 and R8G8B8A8 and X1R5G5B5 all arrive through the same
// fields and differ only here. `bits` is the channel's width; the extract
// replicates the high bits downward exactly as Unpack565 does, so a 5-bit
// channel of all ones reaches 255 instead of 248.
struct ChannelMask
{
    std::uint32_t mask = 0;
    std::uint32_t shift = 0;
    std::uint32_t bits = 0;

    static ChannelMask From(std::uint32_t mask)
    {
        ChannelMask channel;
        channel.mask = mask;
        if (mask == 0)
        {
            return channel;
        }
        while ((mask & 1u) == 0u)
        {
            mask >>= 1;
            ++channel.shift;
        }
        while ((mask & 1u) != 0u)
        {
            mask >>= 1;
            ++channel.bits;
        }
        return channel;
    }

    std::uint8_t Extract(std::uint32_t pixel, std::uint8_t absent) const
    {
        if (bits == 0)
        {
            return absent;
        }
        const std::uint32_t raw = (pixel & mask) >> shift;
        if (bits >= 8)
        {
            return static_cast<std::uint8_t>(raw >> (bits - 8));
        }
        // Replicate the pattern upward so full scale reaches 0xFF rather than
        // stopping short: a 5-bit 0x1F becomes 0xFF, not 0xF8. Written as a
        // fill loop rather than the usual two-shift trick because that trick
        // only works for bits >= 4, and a 1-bit alpha channel (X1R5G5B5) is
        // one of the layouts these masks describe.
        std::uint32_t value = 0;
        std::uint32_t filled = 0;
        while (filled < 8)
        {
            if (8u - filled >= bits)
            {
                value |= raw << (8u - filled - bits);
                filled += bits;
            }
            else
            {
                value |= raw >> (bits - (8u - filled));
                filled = 8u;
            }
        }
        return static_cast<std::uint8_t>(value & 0xFFu);
    }
};

DdsImage DecodeBlocks(
    const std::vector<std::uint8_t>& bytes,
    BlockFormat format,
    std::uint32_t width,
    std::uint32_t height
)
{
    const std::uint32_t stride = BlockBytes(format);
    const std::uint32_t blocksWide = (width + 3u) / 4u;
    const std::uint32_t blocksHigh = (height + 3u) / 4u;
    const std::size_t need =
        static_cast<std::size_t>(blocksWide) * blocksHigh * stride;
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
            // Alpha first, because BC2 and BC3 put it ahead of the colour
            // block and BC1 has none. `colour` lands on the 8 colour bytes
            // whichever codec this is.
            const std::uint8_t* colour =
                format == BlockFormat::Bc1 ? block : block + 8;

            std::uint64_t explicitAlpha = 0;
            std::uint8_t alphaPalette[8] = {};
            std::uint64_t alphaIndices = 0;
            if (format == BlockFormat::Bc2)
            {
                explicitAlpha =
                    static_cast<std::uint64_t>(ReadU32(block))
                    | (static_cast<std::uint64_t>(ReadU32(block + 4)) << 32);
            }
            else if (format == BlockFormat::Bc3)
            {
                // Two endpoints then sixteen 3-bit indices. Endpoint order
                // decides whether the ramp has six interpolated values plus
                // explicit 0 and 255, or seven interpolated values -- the
                // same convention BC1's colour block uses, applied to alpha.
                const std::uint8_t a0 = block[0];
                const std::uint8_t a1 = block[1];
                alphaPalette[0] = a0;
                alphaPalette[1] = a1;
                if (a0 > a1)
                {
                    for (std::uint32_t at = 1; at < 7; ++at)
                    {
                        alphaPalette[at + 1] = static_cast<std::uint8_t>(
                            ((7u - at) * a0 + at * a1) / 7u);
                    }
                }
                else
                {
                    for (std::uint32_t at = 1; at < 5; ++at)
                    {
                        alphaPalette[at + 1] = static_cast<std::uint8_t>(
                            ((5u - at) * a0 + at * a1) / 5u);
                    }
                    alphaPalette[6] = 0u;
                    alphaPalette[7] = 255u;
                }
                for (std::uint32_t at = 0; at < 6; ++at)
                {
                    alphaIndices |=
                        static_cast<std::uint64_t>(block[2 + at]) << (8u * at);
                }
            }

            const std::uint16_t colour0 = ReadU16(colour);
            const std::uint16_t colour1 = ReadU16(colour + 2);
            const std::uint32_t indices = ReadU32(colour + 4);

            const Rgb c0 = Unpack565(colour0);
            const Rgb c1 = Unpack565(colour1);
            // BC2 and BC3 always interpolate four colours -- they carry
            // explicit alpha, so there is no transparent slot to encode. BC1
            // has no alpha block, so it signals one-bit alpha by ordering its
            // endpoints: colour0 <= colour1 means index 3 is transparent and
            // the two middle colours become halves rather than thirds.
            const bool fourColour =
                format != BlockFormat::Bc1 || colour0 > colour1;
            Rgb palette[4] = {c0, c1, {}, {}};
            bool punchThrough = false;
            if (fourColour)
            {
                palette[2] = {
                    static_cast<std::uint8_t>((2u * c0.r + c1.r) / 3u),
                    static_cast<std::uint8_t>((2u * c0.g + c1.g) / 3u),
                    static_cast<std::uint8_t>((2u * c0.b + c1.b) / 3u)
                };
                palette[3] = {
                    static_cast<std::uint8_t>((c0.r + 2u * c1.r) / 3u),
                    static_cast<std::uint8_t>((c0.g + 2u * c1.g) / 3u),
                    static_cast<std::uint8_t>((c0.b + 2u * c1.b) / 3u)
                };
            }
            else
            {
                palette[2] = {
                    static_cast<std::uint8_t>((c0.r + c1.r) / 2u),
                    static_cast<std::uint8_t>((c0.g + c1.g) / 2u),
                    static_cast<std::uint8_t>((c0.b + c1.b) / 2u)
                };
                palette[3] = {0u, 0u, 0u};
                punchThrough = true;
            }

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
                    std::uint8_t alpha8 = 255u;
                    if (format == BlockFormat::Bc2)
                    {
                        const std::uint8_t alpha4 = static_cast<std::uint8_t>(
                            (explicitAlpha >> (4u * pixel)) & 0xFu);
                        alpha8 = static_cast<std::uint8_t>(
                            (alpha4 << 4) | alpha4);
                    }
                    else if (format == BlockFormat::Bc3)
                    {
                        alpha8 = alphaPalette[
                            (alphaIndices >> (3u * pixel)) & 0x7u];
                    }
                    else if (punchThrough && index == 3u)
                    {
                        alpha8 = 0u;
                    }
                    std::uint8_t* dst = image.rgba.data()
                        + (static_cast<std::size_t>(y) * width + x) * 4u;
                    dst[0] = palette[index].r;
                    dst[1] = palette[index].g;
                    dst[2] = palette[index].b;
                    dst[3] = alpha8;
                }
            }
            block += stride;
        }
    }
    return image;
}

DdsImage DecodePalette8(
    const std::vector<std::uint8_t>& bytes,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t rowPitch
)
{
    constexpr std::size_t paletteOffset = 128u;
    constexpr std::size_t surfaceOffset = paletteOffset + 256u * 4u;
    if (bytes.size() < surfaceOffset)
    {
        return Fail(DdsStatus::Truncated, "the DDS ends inside its P8 palette");
    }
    if (rowPitch < width)
    {
        return Fail(DdsStatus::DimensionsInvalid,
            "the P8 row pitch is smaller than its width");
    }
    const std::uint64_t needed = static_cast<std::uint64_t>(height - 1u) * rowPitch + width;
    if (needed > bytes.size() - surfaceOffset)
    {
        return Fail(DdsStatus::Truncated, "the DDS ends before its level-0 P8 indices");
    }

    DdsImage image;
    const std::uint64_t pixels = static_cast<std::uint64_t>(width) * height;
    if (pixels > image.rgba.max_size() / 4u)
    {
        return Fail(DdsStatus::DimensionsInvalid, "the P8 surface is too large for RGBA8");
    }
    image.width = width;
    image.height = height;
    image.rgba.resize(static_cast<std::size_t>(pixels) * 4u);
    const auto* palette = bytes.data() + paletteOffset;
    const auto* surface = bytes.data() + surfaceOffset;
    auto* dst = image.rgba.data();
    for (std::uint32_t row = 0; row < height; ++row)
    {
        const auto* indices = surface + static_cast<std::size_t>(row) * rowPitch;
        for (std::uint32_t column = 0; column < width; ++column)
        {
            dst = std::copy_n(palette + 4u * indices[column], 4u, dst);
        }
    }
    return image;
}

DdsImage DecodeUncompressed(
    const std::vector<std::uint8_t>& bytes,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t bitCount,
    std::uint32_t declaredPitch,
    bool hasDeclaredPitch,
    std::uint32_t redMask,
    std::uint32_t greenMask,
    std::uint32_t blueMask,
    std::uint32_t alphaMask
)
{
    if (bitCount != 16 && bitCount != 24 && bitCount != 32)
    {
        return Fail(DdsStatus::UnsupportedFormat,
            "an uncompressed DDS at " + std::to_string(bitCount)
                + " bits per pixel is not supported (16, 24 and 32 are)");
    }
    if (redMask == 0 && greenMask == 0 && blueMask == 0)
    {
        return Fail(DdsStatus::UnsupportedFormat,
            "an uncompressed DDS declares no colour channel masks");
    }

    const std::uint32_t bytesPerPixel = bitCount / 8u;
    const std::uint32_t tightPitch = width * bytesPerPixel;
    // Rows may be padded. DDSD_PITCH means the header's pitch is authoritative;
    // honour it when it is at least a tight row, because a smaller value is a
    // header that disagrees with itself and following it would read into the
    // previous row.
    const std::uint32_t pitch =
        hasDeclaredPitch && declaredPitch >= tightPitch
            ? declaredPitch
            : tightPitch;
    const std::size_t need =
        static_cast<std::size_t>(pitch) * (height - 1u) + tightPitch;
    if (bytes.size() < 128u + need)
    {
        return Fail(DdsStatus::Truncated,
            "the DDS ends before its pixel data");
    }

    const ChannelMask red = ChannelMask::From(redMask);
    const ChannelMask green = ChannelMask::From(greenMask);
    const ChannelMask blue = ChannelMask::From(blueMask);
    const ChannelMask alpha = ChannelMask::From(alphaMask);

    DdsImage image;
    image.width = width;
    image.height = height;
    image.rgba.assign(static_cast<std::size_t>(width) * height * 4u, 255u);

    for (std::uint32_t y = 0; y < height; ++y)
    {
        const std::uint8_t* row = bytes.data() + 128u
            + static_cast<std::size_t>(y) * pitch;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::uint8_t* at = row + static_cast<std::size_t>(x)
                * bytesPerPixel;
            std::uint32_t packed = 0;
            for (std::uint32_t byte = 0; byte < bytesPerPixel; ++byte)
            {
                packed |= static_cast<std::uint32_t>(at[byte]) << (8u * byte);
            }
            std::uint8_t* dst = image.rgba.data()
                + (static_cast<std::size_t>(y) * width + x) * 4u;
            dst[0] = red.Extract(packed, 0u);
            dst[1] = green.Extract(packed, 0u);
            dst[2] = blue.Extract(packed, 0u);
            // No alpha mask means opaque. A 32bpp X8R8G8B8 carries a byte
            // there that is not alpha, and treating it as one would make every
            // such sprite invisible.
            dst[3] = alpha.Extract(packed, 255u);
        }
    }
    return image;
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
    //    8: flags          12: height        16: width
    //   20: pitch or linear size             28: mipMapCount
    //   76: pixel format block, 32 bytes:
    //       80: flags      84: fourCC        88: bits per pixel
    //       92: R mask     96: G mask       100: B mask      104: A mask
    //  112: caps2 (cubemap and volume bits)
    const std::uint32_t headerFlags = ReadU32(bytes.data() + 8);
    const std::uint32_t height = ReadU32(bytes.data() + 12);
    const std::uint32_t width = ReadU32(bytes.data() + 16);
    const std::uint32_t pitch = ReadU32(bytes.data() + 20);
    const std::uint32_t pixelFormatFlags = ReadU32(bytes.data() + 80);
    const std::uint8_t* fourCc = bytes.data() + 84;
    const std::uint32_t bitCount = ReadU32(bytes.data() + 88);
    const std::uint32_t caps2 = ReadU32(bytes.data() + 112);
    if (width == 0 || height == 0)
    {
        return Fail(DdsStatus::DimensionsInvalid, "the DDS has no area");
    }
    // Checked before the format, because these change what the surface data
    // MEANS rather than how a pixel is packed: a cubemap's payload is six
    // faces and a volume's is a stack of slices. Decoding either as a plain 2D
    // surface yields the first face or slice and looks like ordinary art.
    if ((caps2 & 0x200u) != 0u)
    {
        return Fail(DdsStatus::UnsupportedFormat,
            "a DDS cubemap is not supported");
    }
    if ((caps2 & 0x200000u) != 0u)
    {
        return Fail(DdsStatus::UnsupportedFormat,
            "a DDS volume texture is not supported");
    }
    // A mip chain is READ AT LEVEL 0 and the rest ignored.
    //
    // Level 0 comes first, so the smaller levels sit past everything decoded
    // below and cost nothing to skip. Refusing the file over them -- which is
    // what this used to do -- would reject about a fifth of the GUI sprite
    // corpus for carrying data no UI at a fixed size needs.

    constexpr std::uint32_t paletteIndexed8 = 0x20u;
    const bool hasDeclaredPitch = (headerFlags & 0x8u) != 0u;
    if ((pixelFormatFlags & paletteIndexed8) != 0u)
    {
        if (pixelFormatFlags != paletteIndexed8 || bitCount != 8u)
        {
            return Fail(DdsStatus::UnsupportedFormat,
                "unsupported palette-indexed DDS layout (expected 8-bit P8)");
        }
        return DecodePalette8(bytes, width, height, hasDeclaredPitch ? pitch : width);
    }
    const bool isFourCc = (pixelFormatFlags & 0x4u) != 0;
    if (isFourCc)
    {
        const auto is = [fourCc](const char* tag)
        {
            return fourCc[0] == tag[0] && fourCc[1] == tag[1]
                && fourCc[2] == tag[2] && fourCc[3] == tag[3];
        };
        if (is("DXT1"))
        {
            return DecodeBlocks(bytes, BlockFormat::Bc1, width, height);
        }
        if (is("DXT3"))
        {
            return DecodeBlocks(bytes, BlockFormat::Bc2, width, height);
        }
        if (is("DXT5"))
        {
            return DecodeBlocks(bytes, BlockFormat::Bc3, width, height);
        }
        if (is("DX10"))
        {
            return Fail(DdsStatus::UnsupportedFormat,
                "a DX10 extended-header DDS is not supported -- its real "
                "format is a DXGI enum after the header");
        }
        // DXT2 and DXT4 are the premultiplied-alpha spellings of BC2 and BC3.
        // Their blocks decode identically, but the colour has already been
        // multiplied by alpha, so handing the result to a normal alpha blend
        // double-darkens every edge. Named rather than lumped in with the
        // unknown, because the failure is subtle and the fix is a content one.
        if (is("DXT2") || is("DXT4"))
        {
            return Fail(DdsStatus::UnsupportedFormat,
                std::string("premultiplied-alpha DDS (")
                    + static_cast<char>(fourCc[0])
                    + static_cast<char>(fourCc[1])
                    + static_cast<char>(fourCc[2])
                    + static_cast<char>(fourCc[3])
                    + ") is not supported");
        }
        return Fail(DdsStatus::UnsupportedFormat,
            std::string("unsupported DDS fourCC '")
                + static_cast<char>(fourCc[0])
                + static_cast<char>(fourCc[1])
                + static_cast<char>(fourCc[2])
                + static_cast<char>(fourCc[3])
                + "'");
    }
    // DDPF_RGB = 0x40. DDPF_ALPHAPIXELS = 0x1 says the alpha mask is real.
    if ((pixelFormatFlags & 0x40u) != 0u)
    {
        const std::uint32_t alphaMask = (pixelFormatFlags & 0x1u) != 0u
            ? ReadU32(bytes.data() + 104)
            : 0u;
        return DecodeUncompressed(
            bytes,
            width,
            height,
            bitCount,
            pitch,
            hasDeclaredPitch,
            ReadU32(bytes.data() + 92),
            ReadU32(bytes.data() + 96),
            ReadU32(bytes.data() + 100),
            alphaMask
        );
    }
    return Fail(DdsStatus::UnsupportedFormat,
        "unsupported DDS pixel format flags: " + std::to_string(pixelFormatFlags));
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
