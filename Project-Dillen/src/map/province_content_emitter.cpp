#include "province_content_emitter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>
#include <utility>
#include <vector>

#include "package_content_digest.hpp"
#include "raster_province_centroids.hpp"

namespace dillen::adapter {

namespace {

ProvinceContentReport Fail(
    ProvinceContentStatus status,
    std::string message
)
{
    ProvinceContentReport report;
    report.status = status;
    report.message = std::move(message);
    return report;
}

// Reads a true-colour TGA (image type 2 or RLE type 10, 24 or 32 bpp) into
// RGBA8, top row first. The terrain sheets are uncompressed; the authored
// border coverage atlases may be RLE. Supporting both here keeps the emitted
// Presentation asset independent of the source container at run time.
bool ReadUncompressedTga(
    const std::filesystem::path& path,
    std::uint32_t& width,
    std::uint32_t& height,
    std::vector<std::uint8_t>& rgba
)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return false;
    }
    const std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(stream)),
        std::istreambuf_iterator<char>()
    );
    if (bytes.size() < 18 || bytes[1] != 0
        || (bytes[2] != 2 && bytes[2] != 10))
    {
        return false;
    }
    width = static_cast<std::uint32_t>(bytes[12])
        | (static_cast<std::uint32_t>(bytes[13]) << 8);
    height = static_cast<std::uint32_t>(bytes[14])
        | (static_cast<std::uint32_t>(bytes[15]) << 8);
    const std::uint8_t depth = bytes[16];
    if ((depth != 24 && depth != 32) || width == 0 || height == 0)
    {
        return false;
    }
    const std::size_t channels = depth / 8u;
    const std::size_t start = 18u + bytes[0];
    const std::size_t pixelCount =
        static_cast<std::size_t>(width) * height;
    const std::size_t need = pixelCount * channels;
    std::vector<std::uint8_t> decoded;
    if (bytes[2] == 2)
    {
        if (bytes.size() < start + need)
        {
            return false;
        }
        decoded.assign(bytes.begin() + static_cast<std::ptrdiff_t>(start),
            bytes.begin() + static_cast<std::ptrdiff_t>(start + need));
    }
    else
    {
        decoded.reserve(need);
        std::size_t cursor = start;
        while (decoded.size() < need && cursor < bytes.size())
        {
            const std::uint8_t header = bytes[cursor++];
            const std::size_t count = (header & 0x7Fu) + 1u;
            if ((header & 0x80u) != 0u)
            {
                if (cursor + channels > bytes.size()
                    || decoded.size() + count * channels > need)
                {
                    return false;
                }
                for (std::size_t at = 0; at < count; ++at)
                {
                    decoded.insert(decoded.end(),
                        bytes.begin() + static_cast<std::ptrdiff_t>(cursor),
                        bytes.begin()
                            + static_cast<std::ptrdiff_t>(cursor + channels));
                }
                cursor += channels;
            }
            else
            {
                const std::size_t packetBytes = count * channels;
                if (cursor + packetBytes > bytes.size()
                    || decoded.size() + packetBytes > need)
                {
                    return false;
                }
                decoded.insert(decoded.end(),
                    bytes.begin() + static_cast<std::ptrdiff_t>(cursor),
                    bytes.begin()
                        + static_cast<std::ptrdiff_t>(cursor + packetBytes));
                cursor += packetBytes;
            }
        }
        if (decoded.size() != need)
        {
            return false;
        }
    }
    const bool topDown = (bytes[17] & 0x20) != 0;
    const bool rightToLeft = (bytes[17] & 0x10) != 0;
    rgba.assign(static_cast<std::size_t>(width) * height * 4u, 255u);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        const std::uint32_t sourceRow = topDown ? y : (height - 1 - y);
        const std::size_t in =
            static_cast<std::size_t>(sourceRow) * width * channels;
        std::uint8_t* dst =
            rgba.data() + static_cast<std::size_t>(y) * width * 4u;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::uint32_t sourceColumn =
                rightToLeft ? (width - 1u - x) : x;
            const std::uint8_t* p = decoded.data() + in
                + static_cast<std::size_t>(sourceColumn) * channels;
            dst[x * 4u + 0] = p[2];
            dst[x * 4u + 1] = p[1];
            dst[x * 4u + 2] = p[0];
            dst[x * 4u + 3] = channels == 4 ? p[3] : 255u;
        }
    }
    return true;
}

// Reads a BC2 (DXT3) DDS into RGBA8, top row first -- only the base level:
// a mip chain past it, if the file has one, sits after the bytes this reads
// and is left untouched, the same tolerance ReadUncompressedDds applies for
// the same reason (sea_normal.dds ships ten levels; the baked colour map
// ships one). A different FourCC is still refused rather than half-handled;
// see dds_image.cpp in the presentation layer for the fuller decoder this one
// deliberately does not share a translation unit with -- the emitter cannot
// link dillen::presentation; the algorithm is inline here instead, on the
// same corpus file dds_image_probe already holds to real landmarks.
bool ReadDxt3Dds(
    const std::filesystem::path& path,
    std::uint32_t& width,
    std::uint32_t& height,
    std::vector<std::uint8_t>& rgba
)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return false;
    }
    const std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(stream)),
        std::istreambuf_iterator<char>()
    );
    if (bytes.size() < 128 || bytes[0] != 'D' || bytes[1] != 'D'
        || bytes[2] != 'S' || bytes[3] != ' ')
    {
        return false;
    }
    const auto u32 = [&bytes](std::size_t at)
    {
        return static_cast<std::uint32_t>(bytes[at])
            | (static_cast<std::uint32_t>(bytes[at + 1]) << 8)
            | (static_cast<std::uint32_t>(bytes[at + 2]) << 16)
            | (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
    };
    height = u32(12);
    width = u32(16);
    const std::uint32_t pixelFormatFlags = u32(80);
    if (width == 0 || height == 0
        || (pixelFormatFlags & 0x4u) == 0
        || bytes[84] != 'D' || bytes[85] != 'X' || bytes[86] != 'T'
        || bytes[87] != '3')
    {
        return false;
    }
    const std::uint32_t blocksWide = (width + 3u) / 4u;
    const std::uint32_t blocksHigh = (height + 3u) / 4u;
    const std::size_t need =
        static_cast<std::size_t>(blocksWide) * blocksHigh * 16u;
    if (bytes.size() < 128u + need)
    {
        return false;
    }

    const auto unpack565 = [](std::uint16_t value)
    {
        const std::uint8_t r5 = static_cast<std::uint8_t>((value >> 11) & 0x1Fu);
        const std::uint8_t g6 = static_cast<std::uint8_t>((value >> 5) & 0x3Fu);
        const std::uint8_t b5 = static_cast<std::uint8_t>(value & 0x1Fu);
        return std::array<std::uint8_t, 3>{
            static_cast<std::uint8_t>((r5 << 3) | (r5 >> 2)),
            static_cast<std::uint8_t>((g6 << 2) | (g6 >> 4)),
            static_cast<std::uint8_t>((b5 << 3) | (b5 >> 2))
        };
    };

    rgba.assign(static_cast<std::size_t>(width) * height * 4u, 255u);
    const std::uint8_t* block = bytes.data() + 128u;
    for (std::uint32_t by = 0; by < blocksHigh; ++by)
    {
        for (std::uint32_t bx = 0; bx < blocksWide; ++bx)
        {
            std::uint64_t alphaBits = 0;
            for (int i = 0; i < 8; ++i)
            {
                alphaBits |= static_cast<std::uint64_t>(block[i]) << (8 * i);
            }
            const std::uint16_t colour0 = static_cast<std::uint16_t>(
                block[8] | (static_cast<std::uint16_t>(block[9]) << 8));
            const std::uint16_t colour1 = static_cast<std::uint16_t>(
                block[10] | (static_cast<std::uint16_t>(block[11]) << 8));
            const std::uint32_t indices =
                static_cast<std::uint32_t>(block[12])
                | (static_cast<std::uint32_t>(block[13]) << 8)
                | (static_cast<std::uint32_t>(block[14]) << 16)
                | (static_cast<std::uint32_t>(block[15]) << 24);

            const std::array<std::uint8_t, 3> c0 = unpack565(colour0);
            const std::array<std::uint8_t, 3> c1 = unpack565(colour1);
            const std::array<std::uint8_t, 3> palette[4] = {
                c0,
                c1,
                {
                    static_cast<std::uint8_t>((2u * c0[0] + c1[0]) / 3u),
                    static_cast<std::uint8_t>((2u * c0[1] + c1[1]) / 3u),
                    static_cast<std::uint8_t>((2u * c0[2] + c1[2]) / 3u)
                },
                {
                    static_cast<std::uint8_t>((c0[0] + 2u * c1[0]) / 3u),
                    static_cast<std::uint8_t>((c0[1] + 2u * c1[1]) / 3u),
                    static_cast<std::uint8_t>((c0[2] + 2u * c1[2]) / 3u)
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
                    std::uint8_t* dst = rgba.data()
                        + (static_cast<std::size_t>(y) * width + x) * 4u;
                    dst[0] = palette[index][0];
                    dst[1] = palette[index][1];
                    dst[2] = palette[index][2];
                    dst[3] = static_cast<std::uint8_t>(
                        (alpha4 << 4) | alpha4);
                }
            }
            block += 16;
        }
    }
    return true;
}

// Reads an uncompressed 24 or 32bpp DDS (DDPF_RGB, optionally |
// DDPF_ALPHAPIXELS) into RGBA8, top row first. HOI3's tool wrote these with
// masks R=0x00FF0000 G=0x0000FF00 B=0x000000FF (A=0xFF000000 when present),
// which in little-endian memory is byte order B,G,R[,A]; this does not
// re-derive the masks, it assumes that one layout, which is what the
// corpus's files use.
//
// The row stride is computed from width * bytesPerPixel, never read from the
// header's pitch-or-linear-size field: that field is declared as ONE of two
// different things depending which flag the writing tool set -- a per-row
// pitch for some of these files, the total image size for others (water.dds
// is the total size; treating it as a stride reads three-quarters of the
// image past the end) -- and the uncompressed row layout has no padding
// beyond the byte, so recomputing it is both simpler and correct either way.
bool ReadUncompressedDds(
    const std::filesystem::path& path,
    std::uint32_t& width,
    std::uint32_t& height,
    std::vector<std::uint8_t>& rgba
)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return false;
    }
    const std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(stream)),
        std::istreambuf_iterator<char>()
    );
    if (bytes.size() < 128 || bytes[0] != 'D' || bytes[1] != 'D'
        || bytes[2] != 'S' || bytes[3] != ' ')
    {
        return false;
    }
    const auto u32 = [&bytes](std::size_t at)
    {
        return static_cast<std::uint32_t>(bytes[at])
            | (static_cast<std::uint32_t>(bytes[at + 1]) << 8)
            | (static_cast<std::uint32_t>(bytes[at + 2]) << 16)
            | (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
    };
    height = u32(12);
    width = u32(16);
    const std::uint32_t pixelFormatFlags = u32(80);
    const std::uint32_t bitCount = u32(88);
    // A mip chain, if the file has one, follows the base level contiguously;
    // reading only `need` bytes from right after the header is reading the
    // base level and simply not looking at the rest, not an assumption that
    // there is no chain.
    if (width == 0 || height == 0
        || (pixelFormatFlags & 0x4u) != 0     // DDPF_FOURCC -> compressed
        || (bitCount != 24 && bitCount != 32))
    {
        return false;
    }
    const std::uint32_t channels = bitCount / 8u;
    const std::size_t stride = static_cast<std::size_t>(width) * channels;
    const std::size_t need = stride * height;
    if (bytes.size() < 128u + need)
    {
        return false;
    }
    rgba.assign(static_cast<std::size_t>(width) * height * 4u, 255u);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        const std::uint8_t* row = bytes.data() + 128u
            + static_cast<std::size_t>(y) * stride;
        std::uint8_t* dst =
            rgba.data() + static_cast<std::size_t>(y) * width * 4u;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::uint8_t* p = row + static_cast<std::size_t>(x) * channels;
            dst[x * 4u + 0] = p[2];  // R
            dst[x * 4u + 1] = p[1];  // G
            dst[x * 4u + 2] = p[0];  // B
            dst[x * 4u + 3] = channels == 4 ? p[3] : 255u;
        }
    }
    return true;
}

// Reads a BC1 (DXT1) DDS with no mip chain into RGBA8, opaque -- the corpus's
// one BC1 file (base.dds) has no meaningful alpha use here, so the
// punch-through-alpha 3-colour mode (c0 <= c1) is decoded as the same
// 4-colour interpolation as the other case rather than branched on; a fully
// transparent pixel from that mode would be invisible anyway on the layer
// this is used for. See ReadDxt3Dds for the block-decode this shares the
// shape of; BC1 is that block's second half alone, 8 bytes per 4x4 block
// instead of 16.
bool ReadDxt1Dds(
    const std::filesystem::path& path,
    std::uint32_t& width,
    std::uint32_t& height,
    std::vector<std::uint8_t>& rgba
)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return false;
    }
    const std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(stream)),
        std::istreambuf_iterator<char>()
    );
    if (bytes.size() < 128 || bytes[0] != 'D' || bytes[1] != 'D'
        || bytes[2] != 'S' || bytes[3] != ' ')
    {
        return false;
    }
    const auto u32 = [&bytes](std::size_t at)
    {
        return static_cast<std::uint32_t>(bytes[at])
            | (static_cast<std::uint32_t>(bytes[at + 1]) << 8)
            | (static_cast<std::uint32_t>(bytes[at + 2]) << 16)
            | (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
    };
    height = u32(12);
    width = u32(16);
    const std::uint32_t pixelFormatFlags = u32(80);
    if (width == 0 || height == 0 || (pixelFormatFlags & 0x4u) == 0
        || bytes[84] != 'D' || bytes[85] != 'X' || bytes[86] != 'T'
        || bytes[87] != '1')
    {
        return false;
    }
    const std::uint32_t blocksWide = (width + 3u) / 4u;
    const std::uint32_t blocksHigh = (height + 3u) / 4u;
    const std::size_t need =
        static_cast<std::size_t>(blocksWide) * blocksHigh * 8u;
    if (bytes.size() < 128u + need)
    {
        return false;
    }
    const auto unpack565 = [](std::uint16_t value)
    {
        const std::uint8_t r5 = static_cast<std::uint8_t>((value >> 11) & 0x1Fu);
        const std::uint8_t g6 = static_cast<std::uint8_t>((value >> 5) & 0x3Fu);
        const std::uint8_t b5 = static_cast<std::uint8_t>(value & 0x1Fu);
        return std::array<std::uint8_t, 3>{
            static_cast<std::uint8_t>((r5 << 3) | (r5 >> 2)),
            static_cast<std::uint8_t>((g6 << 2) | (g6 >> 4)),
            static_cast<std::uint8_t>((b5 << 3) | (b5 >> 2))
        };
    };
    rgba.assign(static_cast<std::size_t>(width) * height * 4u, 255u);
    const std::uint8_t* block = bytes.data() + 128u;
    for (std::uint32_t by = 0; by < blocksHigh; ++by)
    {
        for (std::uint32_t bx = 0; bx < blocksWide; ++bx)
        {
            const std::uint16_t colour0 = static_cast<std::uint16_t>(
                block[0] | (static_cast<std::uint16_t>(block[1]) << 8));
            const std::uint16_t colour1 = static_cast<std::uint16_t>(
                block[2] | (static_cast<std::uint16_t>(block[3]) << 8));
            const std::uint32_t indices =
                static_cast<std::uint32_t>(block[4])
                | (static_cast<std::uint32_t>(block[5]) << 8)
                | (static_cast<std::uint32_t>(block[6]) << 16)
                | (static_cast<std::uint32_t>(block[7]) << 24);
            const std::array<std::uint8_t, 3> c0 = unpack565(colour0);
            const std::array<std::uint8_t, 3> c1 = unpack565(colour1);
            const std::array<std::uint8_t, 3> palette[4] = {
                c0,
                c1,
                {
                    static_cast<std::uint8_t>((2u * c0[0] + c1[0]) / 3u),
                    static_cast<std::uint8_t>((2u * c0[1] + c1[1]) / 3u),
                    static_cast<std::uint8_t>((2u * c0[2] + c1[2]) / 3u)
                },
                {
                    static_cast<std::uint8_t>((c0[0] + 2u * c1[0]) / 3u),
                    static_cast<std::uint8_t>((c0[1] + 2u * c1[1]) / 3u),
                    static_cast<std::uint8_t>((c0[2] + 2u * c1[2]) / 3u)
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
                    std::uint8_t* dst = rgba.data()
                        + (static_cast<std::size_t>(y) * width + x) * 4u;
                    dst[0] = palette[index][0];
                    dst[1] = palette[index][1];
                    dst[2] = palette[index][2];
                    dst[3] = 255u;
                }
            }
            block += 8;
        }
    }
    return true;
}

// Box-filter downscale of an RGBA8 image. `target` divides both dimensions
// evenly for the corpus files (2048 -> 512, 256 -> 256); the general case
// still averages the source block each output texel covers.
std::vector<std::uint8_t> DownscaleRgba(
    const std::vector<std::uint8_t>& src,
    std::uint32_t sourceWidth,
    std::uint32_t sourceHeight,
    std::uint32_t targetWidth,
    std::uint32_t targetHeight
)
{
    if (targetWidth >= sourceWidth && targetHeight >= sourceHeight)
    {
        return src;
    }
    std::vector<std::uint8_t> out(
        static_cast<std::size_t>(targetWidth) * targetHeight * 4u);
    for (std::uint32_t ty = 0; ty < targetHeight; ++ty)
    {
        const std::uint32_t y0 = ty * sourceHeight / targetHeight;
        const std::uint32_t y1 = (ty + 1) * sourceHeight / targetHeight;
        for (std::uint32_t tx = 0; tx < targetWidth; ++tx)
        {
            const std::uint32_t x0 = tx * sourceWidth / targetWidth;
            const std::uint32_t x1 = (tx + 1) * sourceWidth / targetWidth;
            std::uint64_t sum[4] = {0, 0, 0, 0};
            std::uint64_t n = 0;
            for (std::uint32_t sy = y0; sy < y1; ++sy)
            {
                const std::size_t row =
                    static_cast<std::size_t>(sy) * sourceWidth * 4u;
                for (std::uint32_t sx = x0; sx < x1; ++sx)
                {
                    const std::size_t p = row + static_cast<std::size_t>(sx) * 4u;
                    sum[0] += src[p];
                    sum[1] += src[p + 1];
                    sum[2] += src[p + 2];
                    sum[3] += src[p + 3];
                    ++n;
                }
            }
            std::uint8_t* d = out.data()
                + (static_cast<std::size_t>(ty) * targetWidth + tx) * 4u;
            for (int c = 0; c < 4; ++c)
            {
                d[c] = static_cast<std::uint8_t>(n == 0 ? 0 : sum[c] / n);
            }
        }
    }
    return out;
}

// Slices a source RGBA8 image, at its own native resolution (no
// downscale), into a grid of tileSize-square tiles, row-major, packed as
// consecutive layers of one buffer -- the payload of a texture array, for
// the Phase 3 tiled/chunked near-field material tier.
//
// A tile that runs past the source's real width or height (the source's
// dimensions are essentially never an exact multiple of tileSize) is
// zero-padded rather than clipped or stretched. That padding is never
// actually sampled: the shader that reads this array computes its UV from
// the TRUE source width/height (emitted alongside as native_width /
// native_height), not from columns*tileSize, so a fragment's tile-local
// coordinate can never exceed that tile's real content -- it just never
// asks for the fictional pixels past it.
std::vector<std::uint8_t> PackTextureTiles(
    const std::vector<std::uint8_t>& source,
    std::uint32_t sourceWidth,
    std::uint32_t sourceHeight,
    std::uint32_t tileSize,
    std::uint32_t columns,
    std::uint32_t rows
)
{
    std::vector<std::uint8_t> out(
        static_cast<std::size_t>(columns) * rows * tileSize * tileSize * 4u,
        0u);
    for (std::uint32_t row = 0; row < rows; ++row)
    {
        for (std::uint32_t col = 0; col < columns; ++col)
        {
            const std::uint32_t layer = row * columns + col;
            const std::size_t layerOffset = static_cast<std::size_t>(layer)
                * tileSize * tileSize * 4u;
            const std::uint32_t originX = col * tileSize;
            const std::uint32_t originY = row * tileSize;
            const std::uint32_t copyWidth = originX < sourceWidth
                ? (tileSize < sourceWidth - originX
                    ? tileSize : sourceWidth - originX)
                : 0u;
            const std::uint32_t copyHeight = originY < sourceHeight
                ? (tileSize < sourceHeight - originY
                    ? tileSize : sourceHeight - originY)
                : 0u;
            for (std::uint32_t y = 0; y < copyHeight; ++y)
            {
                const std::uint8_t* src = source.data()
                    + (static_cast<std::size_t>(originY + y) * sourceWidth
                        + originX) * 4u;
                std::uint8_t* dst = out.data() + layerOffset
                    + static_cast<std::size_t>(y) * tileSize * 4u;
                for (std::uint32_t x = 0; x < copyWidth * 4u; ++x)
                {
                    dst[x] = src[x];
                }
            }
        }
    }
    return out;
}

// Accumulates one Package: its files on disk and the sources its content
// digest is taken over.
//
// PackageContentSource::bytes is a string_view, so every emitted text has to
// outlive the digest. `retained` is what keeps it alive -- handing the view a
// moved-from temporary compiles, writes correct files, and then reads freed
// memory when the digest is computed.
class PackageWriter
{
public:
    PackageWriter(std::filesystem::path root, std::size_t expectedFiles)
        : root_(std::move(root))
    {
        retained_.reserve(expectedFiles);
    }

    // Every emitted file is written with '\n' regardless of platform. The
    // content digest is a SHA-256 over raw bytes, so CRLF on Windows and LF
    // elsewhere would give the same corpus two different digests and the
    // Package would be rejected as tampered on whichever platform did not
    // generate it. Repository sources are pinned to LF by .gitattributes;
    // generated sources have no such protection and must be right on their own.
    bool Emit(
        const std::string& relative,
        std::string text,
        ProvinceContentReport& report
    )
    {
        if (retained_.size() == retained_.capacity())
        {
            // A reallocation here would dangle every view already handed out.
            return false;
        }
        retained_.push_back(std::move(text));
        const std::string& stored = retained_.back();
        std::ofstream stream(
            root_ / relative,
            std::ios::binary | std::ios::trunc
        );
        if (!stream)
        {
            return false;
        }
        stream.write(
            stored.data(),
            static_cast<std::streamsize>(stored.size())
        );
        if (!stream)
        {
            return false;
        }
        report.bytes += stored.size();
        ++report.files;
        sources_.push_back({relative, stored});
        return true;
    }

    std::string Digest()
    {
        return kernel::ComputePackageContentDigest(sources_);
    }

private:
    std::filesystem::path root_;
    std::vector<std::string> retained_;
    std::vector<kernel::PackageContentSource> sources_;
};

std::string Manifest(
    const std::string& name,
    const std::string& role,
    const std::string& digest,
    int priority,
    const std::string& dependency,
    const std::string& providedCapability = {}
)
{
    std::string text;
    text += "package_manifest = {\n";
    text += "    name = " + name + "\n";
    text += "    version_major = 1\n";
    text += "    version_minor = 0\n";
    text += "    version_patch = 0\n";
    text += "    role = " + role + "\n";
    text += "    content_digest = \"" + digest + "\"\n";
    text += "    load_priority = " + std::to_string(priority) + "\n";
    if (!dependency.empty())
    {
        text += "    dependencies = {\n";
        text += "        dependency = {\n";
        text += "            name = " + dependency + "\n";
        text += "            minimum_major = 1\n";
        text += "            minimum_minor = 0\n";
        text += "            minimum_patch = 0\n";
        text += "            maximum_major = 2\n";
        text += "            maximum_minor = 0\n";
        text += "            maximum_patch = 0\n";
        text += "            required = yes\n";
        text += "        }\n";
        text += "    }\n";
    }
    if (!providedCapability.empty())
    {
        // A Capability Contract is only usable once its Package says it
        // publishes it. Declaring the contract file alone would leave
        // the Ruleset with a name nothing offers.
        text += "    provides = {\n";
        text += "        capability = {\n";
        text += "            name = " + providedCapability + "\n";
        text += "            version = 1\n";
        text += "        }\n";
        text += "    }\n";
    }
    text += "}\n";
    return text;
}

bool MakeDirectories(
    const std::filesystem::path& root,
    std::initializer_list<const char*> directories
)
{
    std::error_code error;
    for (const char* directory : directories)
    {
        std::filesystem::create_directories(root / directory, error);
        if (error)
        {
            return false;
        }
    }
    return true;
}

}

ProvinceContentReport EmitProvinceContent(
    const ProvinceRasterImport& imported,
    const ProvinceContentOptions& options
)
{
    ProvinceContentReport report;
    // Present only for the demo world. Everything gated on it is gameplay
    // rather than geography; see DemoProductionSlice.
    const DemoProductionSlice* const slice =
        options.slice ? &*options.slice : nullptr;
    if (options.root.empty())
    {
        return Fail(
            ProvinceContentStatus::RootNotWritable,
            "the game content root is empty"
        );
    }

    std::set<std::string> contractPaths{
        "components/geography.dcomponent", "relations/schemas/borders.drelation",
        "capabilities/site_development.dcapability", "packages/contracts.dpackage"};
    for (const auto& source : options.additionalContracts)
    {
        const std::filesystem::path path(source.relativePath);
        const auto normalized = path.lexically_normal().generic_string();
        const auto extension = path.extension().string();
        bool invalid = path.empty() || path.is_absolute() || path.has_root_name()
            || normalized != source.relativePath || source.bytes.empty()
            || source.relativePath.find(':') != std::string::npos
            || source.relativePath.find('\0') != std::string::npos;
        for (const auto& part : path)
            invalid = invalid || part == ".." || part == ".";
        invalid = invalid || (extension != ".dcomponent" && extension != ".drelation" && extension != ".dcapability");
        auto identity = normalized;
        std::transform(identity.begin(), identity.end(), identity.begin(), [](unsigned char character) {
            return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : static_cast<char>(character);
        });
        if (invalid || !contractPaths.insert(identity).second)
            return Fail(ProvinceContentStatus::RootNotWritable, "invalid or overlapping additional contract: " + source.relativePath);
    }

    // Domain-first Dillen-Game layout. Each path is still a separate Source
    // Layer with exactly one Manifest; physical co-location by domain must not
    // blur the Package role boundary enforced by AuthoringSession.
    const std::filesystem::path contractRoot =
        options.root / "map/contracts";
    const std::filesystem::path contentRoot = options.root / "map/world";
    const std::filesystem::path presentationRoot =
        options.root / "presentation/map_world";
    const std::filesystem::path mechanismRoot =
        options.root / "production/map_world";

    // Regeneration owns only these four generated Source Layers. Removing the
    // whole Dillen-Game root would also delete hand-authored mechanisms,
    // Rulesets and source corpora merely because they share the same game.
    std::error_code error;
    for (const std::filesystem::path& generatedRoot : {
            contractRoot, contentRoot, presentationRoot, mechanismRoot})
    {
        std::filesystem::remove_all(generatedRoot, error);
        if (error)
        {
            return Fail(
                ProvinceContentStatus::RootNotWritable,
                "could not clear generated package directory: "
                    + generatedRoot.string()
            );
        }
    }

    // Two Packages, because schemas and instances are different kinds of
    // statement.
    //
    // A Component Schema and a Relation Schema are contracts: they say what a
    // region IS, and a Mechanism Package written against them must be able to
    // depend on them. The entity and relation tables are Content: they say
    // which regions exist in this particular world. Putting both in one
    // Package is refused at load time -- PackageRoleAllows draws exactly this
    // line -- and the refusal is right. A generated world that shipped its
    // schemas inside its Content would be unusable by any mechanism that did
    // not also want that specific map.
    if (!MakeDirectories(
            contractRoot,
            {"packages", "components", "relations/schemas"})
        || !MakeDirectories(
            contentRoot,
            {"packages", "entities", "relations/definitions", "rulesets"})
        || !MakeDirectories(
            presentationRoot,
            {"packages", "assets/rasters"})
        // The demo's directories are the demo's. A plain map that left empty
        // `spawns/` and `mechanisms/` folders behind would still be telling
        // whoever opened it that a mechanism belongs there.
        || (slice != nullptr
            && (!MakeDirectories(contractRoot, {"capabilities"})
                || !MakeDirectories(contentRoot, {"definitions", "spawns"})
                || !MakeDirectories(presentationRoot, {"assets/fonts"})
                || !MakeDirectories(
                    mechanismRoot,
                    {"packages", "mechanisms", "algorithms"}))))
    {
        return Fail(
            ProvinceContentStatus::RootNotWritable,
            "could not create the package directories"
        );
    }

    // --- Contract Package -------------------------------------------------
    PackageWriter contracts(contractRoot, 5 + options.additionalContracts.size());

    std::string component;
    component += "component_schema = {\n";
    component += "    name = " + options.componentName + "\n";
    component += "    version = 1\n";
    component += "    fields = {\n";
    // The province's id in the corpus it came from. Not what the simulation
    // keys on -- Entities have their own stable ids -- but it is what a human
    // matches against the source data, and what the renderer's index texture
    // is built from.
    component += "        field = { name = source_id  kind = integer "
                 " required = yes  default = 0 }\n";
    // Whether the region is water.
    //
    // Declared only when the corpus carried a terrain raster to decide it
    // from. A field that is always present but sometimes meaningless is worse
    // than one that is absent: content downstream can ask whether the Ruleset
    // has this field, and cannot ask whether the zeroes in it mean "land" or
    // "nobody looked".
    if (!imported.seaByIndex.empty())
    {
        component += "        field = { name = is_sea  kind = integer "
                     " required = yes  default = 0 }\n";
    }
    component += "        field = { name = has_position kind = boolean required = yes default = no }\n";
    component += "        field = { name = center_x kind = decimal required = yes default = 0.0 }\n";
    component += "        field = { name = center_y kind = decimal required = yes default = 0.0 }\n";
    component += "        field = { name = width_pixels kind = integer required = yes default = 0 }\n";
    component += "        field = { name = height_pixels kind = integer required = yes default = 0 }\n";
    component += "        field = { name = wrap_width kind = decimal required = yes default = "
        + std::to_string(imported.width) + ".0 }\n";
    component += "        field = { name = terrain kind = string required = no }\n";
    component += "    }\n";
    component += "}\n";
    if (!contracts.Emit(
            "components/geography.dcomponent",
            std::move(component),
            report))
    {
        return Fail(ProvinceContentStatus::WriteFailed, "component schema");
    }

    // Gameplay, not geography: only the demo slice publishes a
    // Capability Contract for a UI to act through.
    if (slice != nullptr)
    {
        // The Capability Contract a UI acts through.
        //
        // Before this, a button carried `action = adjust_level` and the generic
        // control compiler compared that against a string literal it held itself:
        // a Demo's vocabulary written into the engine, and the public contract
        // bypassed entirely. The verb now lives here, in content, and the engine
        // knows only that a control names SOME contract and SOME operation the
        // contract declares.
        std::string capability;
        capability += "capability_contract = {\n";
        capability += "    name = " + slice->capabilityName + "\n";
        capability += "    version = 1\n";
        capability += "    deterministic = yes\n";
        capability += "    operations = { " + slice->capabilityOperation
            + " }\n";
        capability += "}\n";
        if (!contracts.Emit(
                "capabilities/site_development.dcapability",
                std::move(capability),
                report))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "capability contract");
        }
    }

    std::string relationSchema;
    relationSchema += "relation_schema = {\n";
    relationSchema += "    name = " + options.relationName + "\n";
    relationSchema += "    version = 1\n";
    relationSchema += "    source_type = " + options.entityTypeName + "\n";
    relationSchema += "    target_type = " + options.entityTypeName + "\n";
    relationSchema += "    allow_self = no\n";
    relationSchema += "}\n";
    if (!contracts.Emit(
            "relations/schemas/borders.drelation",
            std::move(relationSchema),
            report))
    {
        return Fail(ProvinceContentStatus::WriteFailed, "relation schema");
    }

    const std::string contractName = options.packageName + ".contracts";
    for (const auto& source : options.additionalContracts)
    {
        std::filesystem::create_directories((contractRoot / source.relativePath).parent_path(), error);
        if (error || !contracts.Emit(source.relativePath, source.bytes, report))
            return Fail(ProvinceContentStatus::WriteFailed, "additional contract: " + source.relativePath);
    }
    if (!contracts.Emit(
            "packages/contracts.dpackage",
            Manifest(
                contractName,
                "contract",
                contracts.Digest(),
                0,
                {},
                // Only the demo slice publishes a Capability; a plain map's
                // Contract Package provides schemas and nothing else.
                slice != nullptr ? slice->capabilityName : std::string{}
            ),
            report))
    {
        return Fail(ProvinceContentStatus::WriteFailed, "contract manifest");
    }

    // --- Content Package --------------------------------------------------
    PackageWriter content(contentRoot, 8);

    std::vector<RasterProvinceCentroid> centroids;
    if (!BuildRasterProvinceCentroids(
            imported.width, imported.height, imported.Count(), imported.indexRaster, centroids))
    {
        return Fail(ProvinceContentStatus::WriteFailed, "invalid centroid raster");
    }
    const auto coordinate = [](double value) {
        const auto scaled = static_cast<std::uint64_t>(std::llround(value * 100.0));
        return std::to_string(scaled / 100) + "."
            + std::to_string(100 + scaled % 100).substr(1);
    };

    std::string entities;
    entities.reserve(static_cast<std::size_t>(imported.Count()) * 24 + 512);
    entities += "entity_table = {\n";
    entities += "    entity_type = " + options.entityTypeName + "\n";
    entities += "    name_prefix = " + options.namePrefix + "\n";
    entities += "    component = {\n";
    entities += "        type = " + options.componentName + "\n";
    entities += "        schema_version = 1\n";
    entities += imported.seaByIndex.empty()
        ? "        columns = { source_id has_position center_x center_y width_pixels height_pixels }\n"
        : "        columns = { source_id is_sea has_position center_x center_y width_pixels height_pixels }\n";
    entities += "    }\n";
    entities += "    rows = {\n";
    for (std::uint32_t index = 1; index <= imported.Count(); ++index)
    {
        // The row's own suffix is the dense index, not the corpus id: the
        // index is what the raster and the palette carry, so a name built from
        // it is the one a renderer can reach without a second table.
        entities += "        row = { " + std::to_string(index) + "  "
            + std::to_string(imported.sourceIdByIndex[index]);
        if (!imported.seaByIndex.empty())
        {
            entities += "  ";
            entities += imported.seaByIndex[index] ? "1" : "0";
        }
        const auto& centroid = centroids[index];
        entities += centroid.pixels != 0 && centroid.longitudeDefined ? "  yes" : "  no";
        entities += "  " + coordinate(centroid.u * imported.width)
            + "  " + coordinate(centroid.v * imported.height);
        entities += "  " + std::to_string(centroid.widthPixels)
            + "  " + std::to_string(centroid.heightPixels);
        entities += " }\n";
    }
    entities += "    }\n";
    entities += "}\n";
    report.entities = imported.Count();
    if (!content.Emit(
            "entities/world.dentitytable",
            std::move(entities),
            report))
    {
        return Fail(ProvinceContentStatus::WriteFailed, "entity table");
    }

    std::string relations;
    relations.reserve(imported.adjacency.size() * 28 + 512);
    relations += "relation_table = {\n";
    relations += "    relation = " + options.relationName + "\n";
    relations += "    schema_version = 1\n";
    relations += "    name_prefix = " + options.relationNamePrefix + "\n";
    relations += "    source_entity_type = " + options.entityTypeName + "\n";
    relations += "    target_entity_type = " + options.entityTypeName + "\n";
    relations += "    source_prefix = " + options.namePrefix + "\n";
    relations += "    target_prefix = " + options.namePrefix + "\n";
    relations += "    rows = {\n";
    for (const ProvinceAdjacency& edge : imported.adjacency)
    {
        const std::string first = std::to_string(edge.first);
        const std::string second = std::to_string(edge.second);
        relations += "        row = { " + first + "_" + second + "  " + first
            + "  " + second + " }\n";
    }
    relations += "    }\n";
    relations += "}\n";
    report.relations = static_cast<std::uint32_t>(imported.adjacency.size());
    if (!content.Emit(
            "relations/definitions/world.drelationtable",
            std::move(relations),
            report))
    {
        return Fail(ProvinceContentStatus::WriteFailed, "relation table");
    }

    // One Definition, shared by every province.
    //
    // It binds no role: the province a given instance belongs to is a Spawn's
    // statement, not a Definition's. That is what lets 14187 instances share
    // one Definition instead of needing 14187 of them.
    // The demo's Definition and one Spawn per region. A plain map has
    // regions and borders and no mechanism to put on them.
    if (slice != nullptr)
    {
        std::string definition;
        definition += "mechanism_definition = {\n";
        definition += "    name = " + slice->mechanismDefinitionName + "\n";
        definition += "    mechanism = " + slice->mechanismName + "\n";
        definition += "    schema_version = 1\n";
        // What this Definition publicly offers. The translator refuses to
        // command an instance whose Definition never declared this, so a UI cannot
        // reach a mechanism that has not offered to be reached.
        definition += "    provides_capabilities = { " + slice->capabilityName
            + " }\n";
        definition += "    algorithm = " + slice->algorithmName + "\n";
        definition += "    algorithm_version = 1\n";
        definition += "}\n";
        if (!content.Emit(
                "definitions/site.ddefinition",
                std::move(definition),
                report))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "definition");
        }

        std::string spawns;
        spawns.reserve(static_cast<std::size_t>(imported.Count()) * 32 + 512);
        spawns += "spawn_table = {\n";
        spawns += "    mechanism = " + slice->mechanismName + "\n";
        spawns += "    definition = " + slice->mechanismDefinitionName + "\n";
        spawns += "    name_prefix = " + slice->spawnPrefix + "\n";
        spawns += "    role = province\n";
        spawns += "    target_entity_type = " + options.entityTypeName + "\n";
        spawns += "    target_prefix = " + options.namePrefix + "\n";
        spawns += "    rows = {\n";
        for (std::uint32_t index = 1; index <= imported.Count(); ++index)
        {
            const std::string suffix = std::to_string(index);
            spawns += "        row = { " + suffix + "  " + suffix + " }\n";
        }
        spawns += "    }\n";
        spawns += "}\n";
        report.spawns = imported.Count();
        if (!content.Emit("spawns/world.dspawntable", std::move(spawns), report))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "spawn table");
        }
    }

    std::string ruleset;
    ruleset += "root_ruleset = {\n";
    ruleset += "    name = " + options.rulesetName + "\n";
    ruleset += "    version = 1\n";
    ruleset += "    required_packages = {\n";
    ruleset += "        requirement = { name = " + contractName
        + "  minimum_major = 1 minimum_minor = 0 minimum_patch = 0"
          "  maximum_major = 2 maximum_minor = 0 maximum_patch = 0 }\n";
    ruleset += "        requirement = { name = " + options.packageName
        + "  minimum_major = 1 minimum_minor = 0 minimum_patch = 0"
          "  maximum_major = 2 maximum_minor = 0 maximum_patch = 0 }\n";
    if (slice != nullptr)
    {
        ruleset += "        requirement = { name = "
            + slice->mechanismPackageName
            + "  minimum_major = 1 minimum_minor = 0 minimum_patch = 0"
              "  maximum_major = 2 maximum_minor = 0 maximum_patch = 0 }\n";
    }
    ruleset += "    }\n";
    if (slice != nullptr)
    {
        ruleset += "    required_schemas = { " + slice->mechanismName
            + " = 1 }\n";
        ruleset += "    required_algorithms = { " + slice->algorithmName
            + " = 1 }\n";
        ruleset += "    required_definitions = {\n";
        ruleset += "        requirement = { mechanism = "
            + slice->mechanismName + "  name = "
            + slice->mechanismDefinitionName + " }\n";
        ruleset += "    }\n";
        // Every Spawn, one line. Naming 14187 requirements would move the
        // enormous file into the Ruleset rather than remove it, exactly as
        // it would for the entities and the borders.
        ruleset += "    required_spawns = { all = yes }\n";
    }
    ruleset += "    required_components = { " + options.componentName
        + " = 1 }\n";
    ruleset += "    required_relations = { " + options.relationName
        + " = 1 }\n";
    // Every region and every border, one line each. Naming 55880
    // requirements would move the enormous file into the Ruleset rather
    // than remove it.
    ruleset += "    required_entity_definitions = { all = yes }\n";
    ruleset += "    required_relation_definitions = { all = yes }\n";
    ruleset += "}\n";
    if (!content.Emit("rulesets/world.druleset", std::move(ruleset), report))
    {
        return Fail(ProvinceContentStatus::WriteFailed, "ruleset");
    }

    // The whole Mechanism Package is the slice's.
    if (slice != nullptr)
    {
        // --- Mechanism Package ------------------------------------------------
        //
        // One production mechanism per province, which is what makes this a test
        // of the engine rather than of a picture. 14187 instances is two orders of
        // magnitude past Demo 0.5 and the first time the tick has been asked to
        // carry a real world.
        //
        // The algorithm is deliberately tiny. At this instance count every
        // instruction is multiplied by 14187, and what is being measured is the
        // floor -- what a world costs per tick before any interesting mechanic
        // exists. A large algorithm here would measure the algorithm.
        PackageWriter mechanisms(mechanismRoot, 4);

        std::string mechanism;
        mechanism += "mechanism_template = {\n";
        mechanism += "    name = " + slice->mechanismName + "\n";
        mechanism += "    version = 1\n";
        mechanism += "    fields = {\n";
        mechanism += "        field = { name = level   kind = integer "
                     " required = yes  default = 1 }\n";
        mechanism += "        field = { name = output  kind = decimal "
                     " required = yes  default = 0.0 }\n";
        mechanism += "    }\n";
        mechanism += "    roles = {\n";
        // minimum_count = 1 and bound by the Spawn, not the Definition. One shared
        // Definition plus one Spawn per province is how 14187 instances are told
        // apart; the Spawn registry is what enforces the minimum over the merged
        // bindings.
        mechanism += "        role = { name = province "
                     " reference_kind = entity "
                     " minimum_count = 1  maximum_count = 1 }\n";
        mechanism += "    }\n";
        mechanism += "}\n";
        if (!mechanisms.Emit(
                "mechanisms/production_site.dmechanism",
                std::move(mechanism),
                report))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "mechanism template");
        }

        std::string algorithm;
        algorithm += "algorithm_descriptor = {\n";
        algorithm += "    name = " + slice->algorithmName + "\n";
        algorithm += "    version = 1\n";
        algorithm += "    backend = declarative\n";
        algorithm += "    entry_points = { create tick }\n";
        algorithm += "    deterministic = yes\n";
        algorithm += "    execution_policy = { instruction_budget = 16 "
                     " failure_policy = fail_instance }\n";
        algorithm += "    program = {\n";
        algorithm += "        create = { transition_lifecycle = active }\n";
        algorithm += "        tick = {\n";
        // Reads the province through the role and writes the result to itself.
        // That is the whole mechanic: it exercises a cross-object read and a
        // computed write at map scale, and nothing else.
        algorithm += "            set_field = {\n";
        algorithm += "                field = output\n";
        algorithm += "                op    = mul\n";
        algorithm += "                left  = { role = province "
                     " component = " + options.componentName
                     + "  field = source_id }\n";
        algorithm += "                right = { self_field = level }\n";
        algorithm += "            }\n";
        algorithm += "        }\n";
        algorithm += "    }\n";
        algorithm += "}\n";
        if (!mechanisms.Emit(
                "algorithms/production.dalgorithm",
                std::move(algorithm),
                report))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "algorithm");
        }

        if (!mechanisms.Emit(
                "packages/mechanisms.dpackage",
                Manifest(
                    slice->mechanismPackageName,
                    "mechanism",
                    mechanisms.Digest(),
                    50,
                    contractName
                ),
                report))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "mechanism manifest");
        }
    }

    // --- Presentation Package ---------------------------------------------
    //
    // The index raster: 5616 x 2160 dense province indices, which is 24 MB
    // raw. It is run-length encoded because a province map is enormous flat
    // regions -- the reference corpus averages 27.7 pixels per run, so the
    // encoding is roughly thirteen times smaller and the decode is a memcpy
    // loop.
    //
    // Pairs of (index, count) as little-endian uint16. Runs are taken over the
    // FLAT raster rather than per scanline, so ocean spanning the end of one
    // row and the start of the next costs one run instead of two, and are
    // split at 65535.
    std::string raster;
    raster.reserve(imported.indexRaster.size() / 8);
    {
        const auto append = [&raster](std::uint16_t value)
        {
            raster.push_back(static_cast<char>(value & 0xFFU));
            raster.push_back(static_cast<char>((value >> 8) & 0xFFU));
        };
        std::size_t cursor = 0;
        while (cursor < imported.indexRaster.size())
        {
            const std::uint16_t value = imported.indexRaster[cursor];
            std::size_t run = 1;
            while (cursor + run < imported.indexRaster.size()
                && imported.indexRaster[cursor + run] == value
                && run < 0xFFFFu)
            {
                ++run;
            }
            append(value);
            append(static_cast<std::uint16_t>(run));
            ++report.rasterRuns;
            cursor += run;
        }
    }
    report.rasterBytes = raster.size();
    report.rasterDigest = kernel::ComputeContentDigest(raster);
    {
        std::ofstream stream(
            presentationRoot / "assets/rasters/world.dmapindex",
            std::ios::binary | std::ios::trunc
        );
        if (!stream)
        {
            return Fail(ProvinceContentStatus::WriteFailed, "raster payload");
        }
        stream.write(
            raster.data(),
            static_cast<std::streamsize>(raster.size())
        );
        if (!stream)
        {
            return Fail(ProvinceContentStatus::WriteFailed, "raster payload");
        }
        report.bytes += raster.size();
        ++report.files;
    }

    PackageWriter presentation(presentationRoot, 27);
    std::string asset;
    asset += "presentation_asset = {\n";
    asset += "    name = " + options.rasterAssetName + "\n";
    asset += "    kind = map_index_raster\n";
    asset += "    asset = rasters/world.dmapindex\n";
    asset += "    asset_digest = \"" + report.rasterDigest + "\"\n";
    asset += "    properties = {\n";
    asset += "        format = index16_rle\n";
    asset += "        width = " + std::to_string(imported.width) + "\n";
    asset += "        height = " + std::to_string(imported.height) + "\n";
    asset += "        province_count = "
        + std::to_string(imported.Count()) + "\n";
    asset += "        runs = " + std::to_string(report.rasterRuns) + "\n";
    asset += "    }\n";
    asset += "}\n";
    if (!presentation.Emit("assets/world_raster.dasset", std::move(asset),
            report))
    {
        return Fail(ProvinceContentStatus::WriteFailed, "raster asset");
    }

    // --- terrain and river rasters, when the import produced them ---------
    //
    // Same shape as the index raster: an 8-bit value per pixel, run-length
    // encoded over the flat raster because terrain is large uniform regions
    // (ocean) and rivers are mostly the zero that is not a river. A run is
    // (value : uint8, count : uint16 little-endian), split at 65535.
    const auto encodeBytes = [](const std::vector<std::uint8_t>& pixels,
                                std::uint32_t& runs) -> std::string
    {
        std::string out;
        out.reserve(pixels.size() / 8);
        std::size_t cursor = 0;
        while (cursor < pixels.size())
        {
            const std::uint8_t value = pixels[cursor];
            std::size_t run = 1;
            while (cursor + run < pixels.size()
                && pixels[cursor + run] == value
                && run < 0xFFFFu)
            {
                ++run;
            }
            out.push_back(static_cast<char>(value));
            out.push_back(static_cast<char>(run & 0xFFU));
            out.push_back(static_cast<char>((run >> 8) & 0xFFU));
            ++runs;
            cursor += run;
        }
        return out;
    };
    const auto emitByteRaster =
        [&](const std::vector<std::uint8_t>& pixels,
            const char* payloadRelative,
            const std::string& assetRelative,
            const std::string& assetName,
            const char* kind,
            const std::string& extraProperties,
            std::string& digestOut,
            std::uint64_t& bytesOut,
            std::uint32_t& runsOut) -> bool
    {
        const std::string payload = encodeBytes(pixels, runsOut);
        digestOut = kernel::ComputeContentDigest(payload);
        bytesOut = payload.size();
        {
            std::ofstream stream(
                presentationRoot / payloadRelative,
                std::ios::binary | std::ios::trunc
            );
            if (!stream)
            {
                return false;
            }
            stream.write(payload.data(),
                static_cast<std::streamsize>(payload.size()));
            if (!stream)
            {
                return false;
            }
            report.bytes += payload.size();
            ++report.files;
        }
        std::string declaration;
        declaration += "presentation_asset = {\n";
        declaration += "    name = " + assetName + "\n";
        declaration += "    kind = " + std::string(kind) + "\n";
        declaration += "    asset = "
            + std::string(payloadRelative).substr(
                std::string("assets/").size())
            + "\n";
        declaration += "    asset_digest = \"" + digestOut + "\"\n";
        declaration += "    properties = {\n";
        declaration += "        format = byte8_rle\n";
        declaration += "        width = " + std::to_string(imported.width)
            + "\n";
        declaration += "        height = " + std::to_string(imported.height)
            + "\n";
        declaration += "        runs = " + std::to_string(runsOut) + "\n";
        declaration += extraProperties;
        declaration += "    }\n";
        declaration += "}\n";
        return presentation.Emit(assetRelative, std::move(declaration), report);
    };

    if (!imported.terrainByPixel.empty())
    {
        // The category table, flattened to scalar properties: a Presentation
        // asset that carried a `content` block would be taken for a UI view.
        // Each `terrain_category_<n>` is `name:packedColour:isWater`.
        std::string categories = "        terrain_category_count = "
            + std::to_string(imported.terrainCategories.size()) + "\n";
        for (std::size_t at = 0; at < imported.terrainCategories.size(); ++at)
        {
            const TerrainCategory& category = imported.terrainCategories[at];
            const std::uint32_t packed =
                (static_cast<std::uint32_t>(category.red) << 16)
                | (static_cast<std::uint32_t>(category.green) << 8)
                | static_cast<std::uint32_t>(category.blue);
            categories += "        terrain_category_" + std::to_string(at)
                + " = " + category.name + ":" + std::to_string(packed) + ":"
                + (category.isWater ? "1" : "0") + "\n";
        }
        if (!emitByteRaster(
                imported.terrainByPixel,
                "assets/rasters/world_terrain.dmapbytes",
                "assets/world_terrain.dasset",
                options.terrainAssetName,
                "map_terrain_raster",
                categories,
                report.terrainDigest,
                report.terrainBytes,
                report.terrainRuns))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "terrain raster");
        }
    }

    if (!imported.terrainRawByPixel.empty())
    {
        // No category table -- this raster IS the raw palette index, not a
        // position in one; see ProvinceRasterImport::terrainRawByPixel.
        if (!emitByteRaster(
                imported.terrainRawByPixel,
                "assets/rasters/world_terrain_raw.dmapbytes",
                "assets/world_terrain_raw.dasset",
                options.terrainRawAssetName,
                "map_terrain_raw",
                std::string{},
                report.terrainRawDigest,
                report.terrainRawBytes,
                report.terrainRawRuns))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "raw terrain raster");
        }
    }

    if (!imported.waterByPixel.empty())
    {
        if (!emitByteRaster(
                imported.waterByPixel,
                "assets/rasters/world_water.dmapbytes",
                "assets/world_water.dasset",
                options.waterAssetName,
                "map_water_raster",
                "        feature_bits = river:1,lake:2\n",
                report.waterDigest,
                report.waterBytes,
                report.waterRuns))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "water raster");
        }
    }

    if (!imported.riverWidthByPixel.empty())
    {
        if (!emitByteRaster(
                imported.riverWidthByPixel,
                "assets/rasters/world_river_width.dmapbytes",
                "assets/world_river_width.dasset",
                options.riverWidthAssetName,
                "map_river_width_raster",
                std::string{},
                report.riverWidthDigest,
                report.riverWidthBytes,
                report.riverWidthRuns))
        {
            return Fail(
                ProvinceContentStatus::WriteFailed,
                "river width raster"
            );
        }
    }

    if (!options.landCoverageByPixel.empty())
    {
        const std::uint64_t expectedPixels =
            static_cast<std::uint64_t>(imported.width) * imported.height;
        if (options.landCoverageByPixel.size() != expectedPixels)
        {
            return Fail(
                ProvinceContentStatus::WriteFailed,
                "land coverage size does not match the imported map");
        }
        if (!emitByteRaster(
                options.landCoverageByPixel,
                "assets/rasters/world_land_coverage.dmapbytes",
                "assets/world_land_coverage.dasset",
                options.landCoverageAssetName,
                "map_land_coverage_raster",
                std::string{},
                report.landCoverageDigest,
                report.landCoverageBytes,
                report.landCoverageRuns))
        {
            return Fail(
                ProvinceContentStatus::WriteFailed,
                "land coverage raster");
        }
    }

    // --- terrain detail sheet and legacy alpha map, if present -----------
    //
    // Raw RGBA8 -- a tiling ground pattern does not run-length encode -- with
    // its own asset_digest like every other payload the file catalog does not
    // classify. The sheet stays at source resolution: the runtime repacks it
    // into independently mipmapped array layers and selects the appropriate
    // level from screen derivatives.
    const auto emitTexture =
        [&](const std::vector<std::uint8_t>& rgba,
            std::uint32_t width,
            std::uint32_t height,
            const char* payloadRelative,
            const std::string& assetRelative,
            const std::string& assetName,
            const char* kind,
            const std::string& extraProperties,
            std::string& digestOut,
            std::uint64_t& bytesOut) -> bool
    {
        const std::string payload(
            reinterpret_cast<const char*>(rgba.data()), rgba.size());
        digestOut = kernel::ComputeContentDigest(payload);
        bytesOut = payload.size();
        {
            std::ofstream stream(
                presentationRoot / payloadRelative,
                std::ios::binary | std::ios::trunc);
            if (!stream)
            {
                return false;
            }
            stream.write(payload.data(),
                static_cast<std::streamsize>(payload.size()));
            if (!stream)
            {
                return false;
            }
            report.bytes += payload.size();
            ++report.files;
        }
        std::string declaration;
        declaration += "presentation_asset = {\n";
        declaration += "    name = " + assetName + "\n";
        declaration += "    kind = " + std::string(kind) + "\n";
        declaration += "    asset = "
            + std::string(payloadRelative).substr(
                std::string("assets/").size()) + "\n";
        declaration += "    asset_digest = \"" + digestOut + "\"\n";
        declaration += "    properties = {\n";
        declaration += "        format = rgba8\n";
        declaration += "        width = " + std::to_string(width) + "\n";
        declaration += "        height = " + std::to_string(height) + "\n";
        declaration += extraProperties;
        declaration += "    }\n";
        declaration += "}\n";
        return presentation.Emit(assetRelative, std::move(declaration), report);
    };

    // --- authored border direction/coverage atlas -----------------------
    //
    // Geometry still comes from the exact province/water rasters. This asset
    // supplies coverage and colour across that geometry, matching the source
    // engine's separation between border classification and border artwork.
    if (!options.borderAtlas.empty())
    {
        std::uint32_t atlasWidth = 0;
        std::uint32_t atlasHeight = 0;
        std::vector<std::uint8_t> atlas;
        if (!ReadUncompressedTga(options.borderAtlas, atlasWidth,
                atlasHeight, atlas)
            || options.borderAtlasCellsPerRow == 0
            || options.borderAtlasCellsPerColumn == 0
            || atlasWidth % options.borderAtlasCellsPerRow != 0
            || atlasHeight % options.borderAtlasCellsPerColumn != 0)
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "border coverage atlas could not be read");
        }
        std::string properties;
        properties += "        cells_per_row = "
            + std::to_string(options.borderAtlasCellsPerRow) + "\n";
        properties += "        cells_per_column = "
            + std::to_string(options.borderAtlasCellsPerColumn) + "\n";
        if (!emitTexture(atlas, atlasWidth, atlasHeight,
                "assets/rasters/world_border_atlas.dtexture",
                "assets/world_border_atlas.dasset",
                options.borderAtlasAssetName,
                "map_border_atlas",
                properties,
                report.borderAtlasDigest,
                report.borderAtlasBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "border coverage atlas texture");
        }
    }

    if (!options.terrainDetailSheet.empty())
    {
        std::uint32_t sheetWidth = 0;
        std::uint32_t sheetHeight = 0;
        std::vector<std::uint8_t> sheet;
        if (!ReadUncompressedTga(options.terrainDetailSheet, sheetWidth,
                sheetHeight, sheet))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "terrain detail sheet could not be read");
        }
        const std::uint32_t side = options.detailSheetSize;
        const std::uint32_t cells = options.detailCellsPerSide;
        // texturesheet.tga's real layout, straight from the corpus's own
        // terrain shader (map/source/fx/hoi3/terrain_2_0.fx,
        // GenerateTiles): a 16x16
        // grid indexed by terrain.bmp's raw byte directly
        // (col = byte % 16, row = byte / 16). The sheet is ALREADY laid out
        // this way at its native 2048x2048 -- earlier attempts to
        // reverse-engineer this layout from pixel inspection alone (first a
        // hand-curated crop per broad category, before that an assumption
        // the layout was irregular) were working around a problem that
        // resampling this file whole does not have. A plain downscale (or,
        // at the default 2048 native size, no resampling at all -- see
        // DownscaleRgba) is the entire transform needed now; the shader's
        // existing cellIndex/cellOrigin math already generalizes to any
        // cellsPerSide, it was only ever fed the wrong index (a collapsed
        // broad category instead of this raw byte) and the wrong
        // cellsPerSide (4, from the old curated 11-cell version) before.
        const std::vector<std::uint8_t> scaled =
            DownscaleRgba(sheet, sheetWidth, sheetHeight, side, side);
        if (!emitTexture(scaled, side, side,
                "assets/rasters/world_detail.dtexture",
                "assets/world_terrain_detail.dasset",
                options.detailAssetName,
                "map_detail_texture",
                "        cells_per_side = " + std::to_string(cells) + "\n",
                report.detailDigest, report.detailBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "terrain detail texture");
        }
    }

    if (!options.terrainAlphaMap.empty())
    {
        std::uint32_t alphaWidth = 0;
        std::uint32_t alphaHeight = 0;
        std::vector<std::uint8_t> alpha;
        if (!ReadUncompressedTga(options.terrainAlphaMap, alphaWidth,
                alphaHeight, alpha))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "terrain alpha map could not be read");
        }
        if (!emitTexture(alpha, alphaWidth, alphaHeight,
                "assets/rasters/world_alpha.dtexture",
                "assets/world_terrain_alpha.dasset",
                options.terrainAlphaAssetName,
                "map_detail_alpha",
                std::string{},
                report.terrainAlphaDigest, report.terrainAlphaBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "terrain alpha texture");
        }
    }

    // --- the baked land colour, if the corpus has one --------------------
    if (!options.terrainColormap.empty())
    {
        std::uint32_t colormapWidth = 0;
        std::uint32_t colormapHeight = 0;
        std::vector<std::uint8_t> colormap;
        if (!ReadDxt3Dds(options.terrainColormap, colormapWidth,
                colormapHeight, colormap))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "terrain colour map could not be read");
        }
        if (!emitTexture(colormap, colormapWidth, colormapHeight,
                "assets/rasters/world_colormap.dtexture",
                "assets/world_colormap.dasset",
                options.colormapAssetName,
                "map_colormap",
                std::string{},
                report.colormapDigest, report.colormapBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "terrain colour map texture");
        }
    }

    // --- the same baked land art, at up to 2x resolution for close zoom --
    if (!options.terrainColormapClose.empty())
    {
        std::uint32_t sourceWidth = 0;
        std::uint32_t sourceHeight = 0;
        std::vector<std::uint8_t> source;
        if (!ReadUncompressedDds(options.terrainColormapClose, sourceWidth,
                sourceHeight, source))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "close-zoom terrain colour map could not be read");
        }
        // 2x terrainColormap's 1872x720, not the source's own 5613x2159 --
        // enough more resolution to matter up close, far short of the 48 MB
        // the source ships at.
        const std::uint32_t scaledWidth = 3744;
        const std::uint32_t scaledHeight = 1440;
        const std::vector<std::uint8_t> scaled = DownscaleRgba(
            source, sourceWidth, sourceHeight, scaledWidth, scaledHeight);
        if (!emitTexture(scaled, scaledWidth, scaledHeight,
                "assets/rasters/world_colormap_close.dtexture",
                "assets/world_colormap_close.dasset",
                options.colormapCloseAssetName,
                "map_colormap_close",
                std::string{},
                report.colormapCloseDigest, report.colormapCloseBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "close-zoom terrain colour map texture");
        }

        // --- the same source again, tiled at native resolution ----------
        const std::uint32_t tileSize = options.colormapNearTileSize;
        if (tileSize > 0)
        {
            const std::uint32_t columns =
                (sourceWidth + tileSize - 1) / tileSize;
            const std::uint32_t rows =
                (sourceHeight + tileSize - 1) / tileSize;
            const std::vector<std::uint8_t> tiled = PackTextureTiles(
                source, sourceWidth, sourceHeight, tileSize, columns, rows);
            const std::string gridProperties =
                "        grid_columns = " + std::to_string(columns) + "\n"
                + "        grid_rows = " + std::to_string(rows) + "\n"
                + "        native_width = " + std::to_string(sourceWidth)
                + "\n"
                + "        native_height = " + std::to_string(sourceHeight)
                + "\n";
            if (!emitTexture(tiled, tileSize, tileSize,
                    "assets/rasters/world_colormap_near.dtexture",
                    "assets/world_colormap_near.dasset",
                    options.colormapNearAssetName,
                    "map_colormap_near",
                    gridProperties,
                    report.colormapNearDigest, report.colormapNearBytes))
            {
                return Fail(ProvinceContentStatus::WriteFailed,
                    "near-zoom terrain colour tile array");
            }
        }
    }

    if (!options.terrainColormapWater.empty())
    {
        std::uint32_t sourceWidth = 0;
        std::uint32_t sourceHeight = 0;
        std::vector<std::uint8_t> source;
        if (!ReadUncompressedDds(options.terrainColormapWater, sourceWidth,
                sourceHeight, source))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "terrain water colour map could not be read");
        }
        // Downscaled to the same size as the land colour map -- full raster
        // resolution is not needed at world-map zoom, and this file is 47 MB
        // raw.
        const std::uint32_t scaledWidth = 1872;
        const std::uint32_t scaledHeight = 720;
        const std::vector<std::uint8_t> scaled = DownscaleRgba(
            source, sourceWidth, sourceHeight, scaledWidth, scaledHeight);
        if (!emitTexture(scaled, scaledWidth, scaledHeight,
                "assets/rasters/world_colormap_water.dtexture",
                "assets/world_colormap_water.dasset",
                options.colormapWaterAssetName,
                "map_colormap_water",
                std::string{},
                report.colormapWaterDigest, report.colormapWaterBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "terrain water colour map texture");
        }
    }

    // --- the ocean surface tile, if the corpus has one -------------------
    if (!options.terrainOcean.empty())
    {
        std::uint32_t oceanWidth = 0;
        std::uint32_t oceanHeight = 0;
        std::vector<std::uint8_t> ocean;
        if (!ReadUncompressedDds(options.terrainOcean, oceanWidth,
                oceanHeight, ocean))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "ocean surface tile could not be read");
        }
        if (!emitTexture(ocean, oceanWidth, oceanHeight,
                "assets/rasters/world_ocean.dtexture",
                "assets/world_ocean.dasset",
                options.oceanAssetName,
                "map_ocean_texture",
                std::string{},
                report.oceanDigest, report.oceanBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "ocean surface tile texture");
        }
    }

    // --- the river surface texture, if the corpus has one ----------------
    if (!options.terrainRiverBody.empty())
    {
        std::uint32_t riverBodyWidth = 0;
        std::uint32_t riverBodyHeight = 0;
        std::vector<std::uint8_t> riverBody;
        if (!ReadUncompressedTga(options.terrainRiverBody, riverBodyWidth,
                riverBodyHeight, riverBody))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "river body texture could not be read");
        }
        if (!emitTexture(riverBody, riverBodyWidth, riverBodyHeight,
                "assets/rasters/world_river_body.dtexture",
                "assets/world_river_body.dasset",
                options.riverBodyAssetName,
                "map_river_body_texture",
                std::string{},
                report.riverBodyDigest, report.riverBodyBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "river body texture");
        }
    }

    // --- the river flow/animation texture, if the corpus has one ---------
    if (!options.terrainRiverMovement.empty())
    {
        std::uint32_t riverMovementWidth = 0;
        std::uint32_t riverMovementHeight = 0;
        std::vector<std::uint8_t> riverMovement;
        if (!ReadUncompressedTga(options.terrainRiverMovement,
                riverMovementWidth, riverMovementHeight, riverMovement))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "river movement texture could not be read");
        }
        if (!emitTexture(riverMovement, riverMovementWidth,
                riverMovementHeight,
                "assets/rasters/world_river_movement.dtexture",
                "assets/world_river_movement.dasset",
                options.riverMovementAssetName,
                "map_river_movement_texture",
                std::string{},
                report.riverMovementDigest, report.riverMovementBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "river movement texture");
        }
    }

    // --- the universal grain, if the corpus has one ----------------------
    if (!options.terrainBase.empty())
    {
        std::uint32_t baseWidth = 0;
        std::uint32_t baseHeight = 0;
        std::vector<std::uint8_t> base;
        if (!ReadDxt1Dds(options.terrainBase, baseWidth, baseHeight, base))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "base grain texture could not be read");
        }
        if (!emitTexture(base, baseWidth, baseHeight,
                "assets/rasters/world_base.dtexture",
                "assets/world_base.dasset",
                options.baseAssetName,
                "map_base_texture",
                std::string{},
                report.baseDigest, report.baseBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "base grain texture");
        }
    }

    // --- the ocean's fake-specular normal map, if the corpus has one -----
    if (!options.terrainSeaNormal.empty())
    {
        std::uint32_t seaNormalWidth = 0;
        std::uint32_t seaNormalHeight = 0;
        std::vector<std::uint8_t> seaNormal;
        if (!ReadDxt3Dds(options.terrainSeaNormal, seaNormalWidth,
                seaNormalHeight, seaNormal))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "sea normal map could not be read");
        }
        if (!emitTexture(seaNormal, seaNormalWidth, seaNormalHeight,
                "assets/rasters/world_sea_normal.dtexture",
                "assets/world_sea_normal.dasset",
                options.seaNormalAssetName,
                "map_sea_normal",
                std::string{},
                report.seaNormalDigest, report.seaNormalBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "sea normal map texture");
        }
    }

    // --- a second noise, to keep the normal map's own tiling from reading
    // as a grid once it drives a glint --------------------------------------
    if (!options.terrainShimmerNoise.empty())
    {
        std::uint32_t shimmerWidth = 0;
        std::uint32_t shimmerHeight = 0;
        std::vector<std::uint8_t> shimmer;
        if (!ReadDxt3Dds(options.terrainShimmerNoise, shimmerWidth,
                shimmerHeight, shimmer))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "shimmer noise texture could not be read");
        }
        if (!emitTexture(shimmer, shimmerWidth, shimmerHeight,
                "assets/rasters/world_shimmer_noise.dtexture",
                "assets/world_shimmer_noise.dasset",
                options.shimmerNoiseAssetName,
                "map_shimmer_noise",
                std::string{},
                report.shimmerNoiseDigest, report.shimmerNoiseBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "shimmer noise texture");
        }
    }

    // --- a second, coarser shading layer, if the corpus has one -----------
    if (!options.terrainOverlayTile.empty())
    {
        std::uint32_t overlayWidth = 0;
        std::uint32_t overlayHeight = 0;
        std::vector<std::uint8_t> overlay;
        if (!ReadUncompressedDds(options.terrainOverlayTile, overlayWidth,
                overlayHeight, overlay))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "overlay shading tile could not be read");
        }
        if (!emitTexture(overlay, overlayWidth, overlayHeight,
                "assets/rasters/world_overlay_tile.dtexture",
                "assets/world_overlay_tile.dasset",
                options.overlayTileAssetName,
                "map_overlay_tile",
                std::string{},
                report.overlayTileDigest, report.overlayTileBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "overlay shading tile texture");
        }
    }

    // --- a second, softer ocean detail tile, if the corpus has one -------
    if (!options.terrainWaterBlur.empty())
    {
        std::uint32_t blurWidth = 0;
        std::uint32_t blurHeight = 0;
        std::vector<std::uint8_t> blur;
        if (!ReadUncompressedDds(options.terrainWaterBlur, blurWidth,
                blurHeight, blur))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "water blur tile could not be read");
        }
        if (!emitTexture(blur, blurWidth, blurHeight,
                "assets/rasters/world_water_blur.dtexture",
                "assets/world_water_blur.dasset",
                options.waterBlurAssetName,
                "map_water_blur",
                std::string{},
                report.waterBlurDigest, report.waterBlurBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "water blur tile texture");
        }
    }

    // --- a second noise octave for the universal grain, if any -----------
    if (!options.terrainGrainNoise.empty())
    {
        std::uint32_t grainWidth = 0;
        std::uint32_t grainHeight = 0;
        std::vector<std::uint8_t> grain;
        if (!ReadUncompressedDds(options.terrainGrainNoise, grainWidth,
                grainHeight, grain))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "grain noise texture could not be read");
        }
        if (!emitTexture(grain, grainWidth, grainHeight,
                "assets/rasters/world_grain_noise.dtexture",
                "assets/world_grain_noise.dasset",
                options.grainNoiseAssetName,
                "map_grain_noise",
                std::string{},
                report.grainNoiseDigest, report.grainNoiseBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "grain noise texture");
        }
    }

    // --- the political-mode relief shading, if the corpus has one --------
    if (!options.terrainPoliticalRelief.empty())
    {
        std::uint32_t sourceWidth = 0;
        std::uint32_t sourceHeight = 0;
        std::vector<std::uint8_t> source;
        if (!ReadUncompressedDds(options.terrainPoliticalRelief, sourceWidth,
                sourceHeight, source))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "political relief map could not be read");
        }
        const std::uint32_t scaledWidth = 1872;
        const std::uint32_t scaledHeight = 720;
        const std::vector<std::uint8_t> scaled = DownscaleRgba(
            source, sourceWidth, sourceHeight, scaledWidth, scaledHeight);
        if (!emitTexture(scaled, scaledWidth, scaledHeight,
                "assets/rasters/world_political_relief.dtexture",
                "assets/world_political_relief.dasset",
                options.politicalReliefAssetName,
                "map_political_relief",
                std::string{},
                report.politicalReliefDigest, report.politicalReliefBytes))
        {
            return Fail(ProvinceContentStatus::WriteFailed,
                "political relief map texture");
        }
    }

    // The raster's index -> source_id table.
    //
    // This is what makes a picked pixel name an ENTITY rather than a position
    // in a naming convention. The raster stores dense indices; the world knows
    // its regions by their corpus source_id; nothing else connects the two,
    // and before this the connection was
    // `namePrefix + std::to_string(index)` -- a rule about how the content
    // happened to be spelled, which stops being true the moment anyone renames
    // or reorders anything.
    //
    // It ships on the PRESENTATION side because it describes the raster's
    // encoding, not the world. The world already carries source_id, which is
    // the half that legitimately belongs to it.
    {
        std::string table;
        table.reserve(
            static_cast<std::size_t>(imported.Count() + 1) * 4u
        );
        // Little endian, index 0 first and reserved, so the file is a plain
        // array a loader can index without a header.
        for (std::uint32_t index = 0; index <= imported.Count(); ++index)
        {
            const std::uint32_t sourceId =
                index < imported.sourceIdByIndex.size()
                    ? imported.sourceIdByIndex[index]
                    : 0u;
            for (int shift = 0; shift < 32; shift += 8)
            {
                table.push_back(static_cast<char>(
                    static_cast<unsigned char>((sourceId >> shift) & 0xFFu)
                ));
            }
        }
        report.provinceIdBytes = table.size();
        report.provinceIdDigest = kernel::ComputeContentDigest(table);
        {
            std::ofstream stream(
                presentationRoot / "assets/rasters/world.dprovinceids",
                std::ios::binary | std::ios::trunc
            );
            if (!stream)
            {
                return Fail(
                    ProvinceContentStatus::WriteFailed, "province id table");
            }
            stream.write(
                table.data(),
                static_cast<std::streamsize>(table.size())
            );
            if (!stream)
            {
                return Fail(
                    ProvinceContentStatus::WriteFailed, "province id table");
            }
            report.bytes += table.size();
            ++report.files;
        }
        std::string idAsset;
        idAsset += "presentation_asset = {\n";
        idAsset += "    name = " + options.rasterAssetName + "_ids\n";
        idAsset += "    kind = map_province_ids\n";
        idAsset += "    asset = rasters/world.dprovinceids\n";
        idAsset += "    asset_digest = \""
            + report.provinceIdDigest + "\"\n";
        idAsset += "    properties = {\n";
        idAsset += "        format = source_id32\n";
        idAsset += "        count = "
            + std::to_string(imported.Count()) + "\n";
        // The world side of the correspondence, named by the Package
        // rather than assumed by the loader: which entities carry a
        // source_id, and in which component field.
        idAsset += "        entity_type = " + options.entityTypeName
            + "\n";
        idAsset += "        component = " + options.componentName
            + "\n";
        idAsset += "        component_version = 1\n";
        idAsset += "        source_id_field = source_id\n";
        idAsset += "    }\n";
        idAsset += "}\n";
        if (!presentation.Emit(
                "assets/world_province_ids.dasset",
                std::move(idAsset),
                report))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "province ids");
        }
    }

    // An interface needs a font; a map does not.
    if (slice != nullptr)
    {
        // The UI font. Same shape as the raster: an opaque payload the file
        // catalog never classifies, carried by its own digest rather than by the
        // Package content digest.
        //
        // The ATLAS is not baked here, and that is the point of taking a real font
        // library instead of a bitmap. An atlas is rasterised at one pixel size;
        // baking it would fix the interface to one size and one display, and the
        // reason FreeType is vendored at all is so the size is a runtime decision.
        // So the Package ships the font, and presentation rasterises from it.
        if (!slice->fontPath.empty())
        {
            std::string font;
            {
                std::ifstream stream(slice->fontPath, std::ios::binary);
                if (!stream)
                {
                    return Fail(ProvinceContentStatus::WriteFailed, "font source");
                }
                font.assign(
                    std::istreambuf_iterator<char>(stream),
                    std::istreambuf_iterator<char>()
                );
            }
            if (font.empty())
            {
                return Fail(ProvinceContentStatus::WriteFailed, "font source");
            }
            report.fontBytes = font.size();
            report.fontDigest = kernel::ComputeContentDigest(font);
            {
                std::ofstream stream(
                    presentationRoot / "assets/fonts/ui.ttf",
                    std::ios::binary | std::ios::trunc
                );
                if (!stream)
                {
                    return Fail(ProvinceContentStatus::WriteFailed, "font payload");
                }
                stream.write(
                    font.data(),
                    static_cast<std::streamsize>(font.size())
                );
                if (!stream)
                {
                    return Fail(ProvinceContentStatus::WriteFailed, "font payload");
                }
                report.bytes += font.size();
                ++report.files;
            }
            std::string fontAsset;
            fontAsset += "presentation_asset = {\n";
            fontAsset += "    name = " + slice->fontAssetName + "\n";
            fontAsset += "    kind = font\n";
            fontAsset += "    asset = fonts/ui.ttf\n";
            fontAsset += "    asset_digest = \"" + report.fontDigest
                + "\"\n";
            fontAsset += "    properties = {\n";
            fontAsset += "        format = truetype\n";
            // The size the interface is authored at. A content decision, so
            // it is declared rather than compiled in.
            fontAsset += "        pixel_size = 14\n";
            fontAsset += "        first_codepoint = 32\n";
            fontAsset += "        last_codepoint = 126\n";
            fontAsset += "    }\n";
            fontAsset += "}\n";
            if (!presentation.Emit(
                    "assets/ui_font.dasset",
                    std::move(fontAsset),
                    report))
            {
                return Fail(ProvinceContentStatus::WriteFailed, "font asset");
            }
        }
    }

    // The panel is the demo's interface to the demo's mechanism.
    if (slice != nullptr)
    {
        // A UI binding, and the reason the Presentation Package is worth having a
        // load-time check at all.
        //
        // It has no payload -- a binding is a declaration, not a file -- and it
        // states what a province panel reads. Those references are typed, so the
        // pipeline can refuse the Package if the Ruleset stops providing them,
        // instead of loading cleanly and showing an empty panel.
        std::string binding;
        binding += "presentation_asset = {\n";
        binding += "    name = " + options.rasterAssetName + "_panel\n";
        binding += "    kind = ui_binding\n";
        binding += "    requires = {\n";
        binding += "        mechanism_field = { mechanism = "
            + slice->mechanismName + "  definition = "
            + slice->mechanismDefinitionName + "  field = level }\n";
        binding += "        mechanism_field = { mechanism = "
            + slice->mechanismName + "  definition = "
            + slice->mechanismDefinitionName + "  field = output }\n";
        binding += "        component_field = { component = "
            + options.componentName + "  version = 1  field = source_id }\n";
        binding += "        capability = { name = " + slice->capabilityName
            + "  version = 1 }\n";
        binding += "    }\n";
        binding += "    properties = {\n";
        binding += "        title = province\n";
        // Which role of the Definition claims the Entity a control acts on.
        // The host used to carry this as a string literal, so a Package could
        // only be replaced by one that used the same word for the same idea.
        binding += "        subject_role = " + slice->subjectRoleName
            + "\n";
        binding += "    }\n";
        // The control tree. The Kernel stores this as an untyped tree of text and
        // assigns it no meaning; presentation::ControlTree is the only thing that
        // knows what a panel or a button is. Editing this block changes the
        // interface with no rebuild, which is the property memo section 4.4.4
        // asks for -- and every `field` here must appear in `requires` above, so a
        // Ruleset that stops providing one fails the load.
        binding += "    content = {\n";
        binding += "        panel = {\n";
        binding += "            id = province_panel\n";
        // Which control paints a surface is DECLARED here rather than inferred
        // from an id. The overlay used to paint whichever panel happened to be
        // called "province_panel", so renaming the root in a Package silently
        // lost the background.
        binding += "            background = yes\n";
        binding += "            axis = vertical\n";
        binding += "            padding = 8\n";
        binding += "            gap = 4\n";
        binding += "            label = { id = title  text = \"Province\""
            "  size = 20 }\n";
        binding += "            value = { id = level  text = \"Level: \""
            "  field = level  size = 20 }\n";
        binding += "            value = { id = output  text = \"Output: \""
            "  field = output  size = 20 }\n";
        binding += "            panel = {\n";
        binding += "                id = actions\n";
        binding += "                axis = horizontal\n";
        binding += "                gap = 4\n";
        binding += "                size = 24\n";
        binding += "                button = { id = raise  text = \"+1\""
            "  capability = " + slice->capabilityName
            + "  capability_version = 1"
            "  operation = " + slice->capabilityOperation
            + "  field = level  amount = 1  size = fill"
            "  background = yes }\n";
        binding += "                button = { id = lower  text = \"-1\""
            "  capability = " + slice->capabilityName
            + "  capability_version = 1"
            "  operation = " + slice->capabilityOperation
            + "  field = level  amount = -1  size = fill"
            "  background = yes }\n";
        binding += "            }\n";
        binding += "            panel = { id = spacer  size = fill }\n";
        binding += "        }\n";
        binding += "    }\n";
        binding += "}\n";
        if (!presentation.Emit(
                "assets/province_panel.dasset",
                std::move(binding),
                report))
        {
            return Fail(ProvinceContentStatus::WriteFailed, "panel binding");
        }
    }

    // No dependency: a Presentation Package that participated in the
    // dependency graph could be pulled into the closure by it, and the whole
    // point is that a skin cannot reach the save identity.
    if (!presentation.Emit(
            "packages/presentation.dpackage",
            Manifest(
                options.presentationPackageName,
                "presentation",
                presentation.Digest(),
                200,
                {}
            ),
            report))
    {
        return Fail(
            ProvinceContentStatus::WriteFailed,
            "presentation manifest"
        );
    }

    // Written last: the manifest carries the digest of every other file in its
    // Package, and is itself excluded from that digest.
    report.contentDigest = content.Digest();
    if (!content.Emit(
            "packages/world.dpackage",
            Manifest(
                options.packageName,
                "content",
                report.contentDigest,
                100,
                contractName
            ),
            report))
    {
        return Fail(ProvinceContentStatus::WriteFailed, "content manifest");
    }
    return report;
}

}
