#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dillen::presentation {

// A DDS decoder covering the forms this project's source art actually ships in.
//
// It began as BC2 (DXT3) alone, which was the single format the map source's
// baked terrain colour used. The GUI sprite corpus needs more: across the 51
// `.gfx` files, the textures the sprite definitions name are 65% uncompressed
// 32bpp, 19% BC2, 5% BC1, 3% BC3, and about a fifth of them carry a mip chain.
// A decoder that handled only BC2 could read under a quarter of them.
//
// So: BC1, BC2, BC3 and uncompressed RGB/RGBA are decoded, and a mip chain is
// read at level 0 with the smaller levels skipped -- a UI sprite is drawn at
// one size and the chain is what the original renderer used for minification.
//
// Still refused rather than half-handled, each with a message that names the
// format so a failure is diagnosable rather than just "unsupported":
//
//   * palette-indexed DDS (DDPF_PALETTEINDEXED8). Eight files in the corpus.
//     Reading them means carrying a 1KB palette between the header and the
//     surface, and eight sprites is not worth a second addressing mode that
//     nothing else would exercise.
//   * the DX10 extended header ("DX10" fourCC), which moves the real format
//     into a DXGI enum after the header. Nothing in the corpus uses it.
//   * cubemaps and volume textures. These were claimed as refused before and
//     were not actually checked -- a cubemap decoded as a 2D surface silently
//     yields its +X face, which is the kind of wrong that looks like an art
//     bug forever.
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
