#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "dds_image.hpp"
#include "gui_interpreter.hpp"
#include "syntax_parser.hpp"

// The DDS decoder: BC1, BC2, BC3, uncompressed RGB and P8, on the real corpus and on
// hand-built surfaces.
//
// It began as BC2 alone, for the map source's baked colour map, and grew to
// cover the GUI sprite corpus -- where BC2 is only a fifth of what the sprite
// definitions name and two thirds is uncompressed 32bpp. Two kinds of check
// live here, because neither is sufficient alone:
//
//   * Real files, held to the standard province_raster_import_probe holds
//     terrain.bmp to: not "did it produce bytes" but "is the ocean blank and
//     the desert not". A synthetic surface cannot tell you the corpus is
//     shaped the way the decoder assumes.
//
//   * Hand-built surfaces, one per pixel layout. These are the only way to
//     check the mask arithmetic, because an uncompressed DDS names its
//     channels by bit mask rather than by a layout name -- A8R8G8B8 and
//     A8B8G8R8 differ ONLY in those masks, and a decoder that mixed them up
//     would load every sprite with red and blue swapped while failing no
//     "did it decode" check anywhere. There is no matching reference in the
//     corpus to catch that: the five sprites that ship as both .dds and .tga
//     turn out to be different art at different sizes (one is a white shadow
//     with alpha, the other black), which was verified rather than assumed.

namespace
{
namespace fs = std::filesystem;
using namespace dillen;

const fs::path kColormap =
    "Dillen-Game/map/source/terrain/colormap_no_shadow.dds";
constexpr std::size_t kCorpusDdsCount = 4147;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "dds image: " << what << '\n';
        ++failures;
    }
}

// FNV-1a over a decoded surface. Used to pin BC2 and the P8 research icons.
std::uint64_t Fnv(const std::vector<std::uint8_t>& bytes)
{
    std::uint64_t hash = 1469598103934665603ull;
    for (const std::uint8_t byte : bytes)
    {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::string Hex(std::uint64_t value)
{
    static const char* digits = "0123456789abcdef";
    std::string out(16, '0');
    for (int at = 15; at >= 0; --at)
    {
        out[static_cast<std::size_t>(at)] = digits[value & 0xFu];
        value >>= 4;
    }
    return out;
}

void WriteU32(std::uint8_t* at, std::uint32_t value)
{
    at[0] = static_cast<std::uint8_t>(value & 0xFFu);
    at[1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    at[2] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
    at[3] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
}

std::vector<std::uint8_t> Header(
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t mipCount
)
{
    std::vector<std::uint8_t> bytes(128, 0);
    bytes[0] = 'D'; bytes[1] = 'D'; bytes[2] = 'S'; bytes[3] = ' ';
    WriteU32(bytes.data() + 12, height);
    WriteU32(bytes.data() + 16, width);
    WriteU32(bytes.data() + 28, mipCount);
    return bytes;
}

// A one-block (4x4) block-compressed DDS. `alpha` is the eight alpha bytes for
// BC2/BC3 and ignored for BC1, whose block is eight bytes total.
std::vector<std::uint8_t> OneBlockDds(
    const char* fourCc,
    std::uint16_t colour0,
    std::uint16_t colour1,
    std::uint32_t indices,
    const std::array<std::uint8_t, 8>& alpha = {}
)
{
    const bool isBc1 = fourCc[3] == '1';
    std::vector<std::uint8_t> bytes = Header(4, 4, 1);
    WriteU32(bytes.data() + 80, 0x4u);   // DDPF_FOURCC
    for (int at = 0; at < 4; ++at)
    {
        bytes[84 + static_cast<std::size_t>(at)] =
            static_cast<std::uint8_t>(fourCc[at]);
    }
    std::vector<std::uint8_t> block(isBc1 ? 8u : 16u, 0u);
    std::uint8_t* colour = block.data() + (isBc1 ? 0 : 8);
    if (!isBc1)
    {
        for (std::size_t at = 0; at < 8; ++at)
        {
            block[at] = alpha[at];
        }
    }
    colour[0] = static_cast<std::uint8_t>(colour0 & 0xFFu);
    colour[1] = static_cast<std::uint8_t>(colour0 >> 8);
    colour[2] = static_cast<std::uint8_t>(colour1 & 0xFFu);
    colour[3] = static_cast<std::uint8_t>(colour1 >> 8);
    WriteU32(colour + 4, indices);
    bytes.insert(bytes.end(), block.begin(), block.end());
    return bytes;
}

// A 1x1 uncompressed DDS with the given masks and the given on-disk bytes.
// One pixel is enough: the masks are the whole of what this path decides.
std::vector<std::uint8_t> OnePixelDds(
    std::uint32_t bitCount,
    std::uint32_t redMask,
    std::uint32_t greenMask,
    std::uint32_t blueMask,
    std::uint32_t alphaMask,
    const std::vector<std::uint8_t>& pixel
)
{
    std::vector<std::uint8_t> bytes = Header(1, 1, 1);
    // DDPF_RGB, plus DDPF_ALPHAPIXELS only when an alpha mask is meant. A
    // 32bpp surface with no alpha flag is X8R8G8B8: the fourth byte is padding
    // and must read as opaque, not as whatever happens to be there.
    WriteU32(bytes.data() + 80, alphaMask != 0 ? 0x41u : 0x40u);
    WriteU32(bytes.data() + 88, bitCount);
    WriteU32(bytes.data() + 92, redMask);
    WriteU32(bytes.data() + 96, greenMask);
    WriteU32(bytes.data() + 100, blueMask);
    WriteU32(bytes.data() + 104, alphaMask);
    bytes.insert(bytes.end(), pixel.begin(), pixel.end());
    return bytes;
}

std::array<int, 4> First(const presentation::DdsImage& image)
{
    return {image.rgba[0], image.rgba[1], image.rgba[2], image.rgba[3]};
}

std::string Show(const std::array<int, 4>& rgba)
{
    return std::to_string(rgba[0]) + "," + std::to_string(rgba[1]) + ","
        + std::to_string(rgba[2]) + "," + std::to_string(rgba[3]);
}

void CheckPaletteIndices()
{
    constexpr std::size_t surface = 0x480u;
    auto bytes = Header(3, 2, 2);
    WriteU32(bytes.data() + 4, 124u);
    WriteU32(bytes.data() + 8, 0xa1007u);
    WriteU32(bytes.data() + 20, 6u);
    WriteU32(bytes.data() + 76, 32u);
    WriteU32(bytes.data() + 80, 0x20u);
    WriteU32(bytes.data() + 88, 8u);
    WriteU32(bytes.data() + 108, 0x401008u);
    bytes.resize(surface);
    WriteU32(bytes.data() + 128u, 0xffa92713u);
    WriteU32(bytes.data() + 128u + 4u * 0x80u, 0x00248152u);
    WriteU32(bytes.data() + 128u + 4u * 0xffu, 0x7a3108c4u);
    bytes.insert(bytes.end(), {0, 0xff, 0x80, 0x80, 0, 0xff, 0x52});
    const std::vector<std::uint8_t> expected = {
        0x13, 0x27, 0xa9, 0xff,  0xc4, 0x08, 0x31, 0x7a,  0x52, 0x81, 0x24, 0,
        0x52, 0x81, 0x24, 0,     0x13, 0x27, 0xa9, 0xff,  0xc4, 0x08, 0x31, 0x7a
    };
    const auto tight = presentation::DecodeDds(bytes);
    Check(tight && tight.width == 3 && tight.height == 2 && tight.rgba == expected,
        "P8 level 0 must use unsigned indices and straight RGBA, not LINEARSIZE as row pitch: "
            + tight.message);

    WriteU32(bytes.data() + 8, 0x2100fu);
    WriteU32(bytes.data() + 20, 4u);
    bytes.resize(surface);
    bytes.insert(bytes.end(), {0, 0xff, 0x80, 0x52, 0x80, 0, 0xff, 0x52, 0x52});
    const auto padded = presentation::DecodeDds(bytes);
    Check(padded && padded.rgba == expected,
        "P8 DDSD_PITCH must skip row padding and not consume mip 1: " + padded.message);
    WriteU32(bytes.data() + 20, 2u);
    Check(presentation::DecodeDds(bytes).status == presentation::DdsStatus::DimensionsInvalid,
        "P8 accepted a declared pitch smaller than the index row");
    WriteU32(bytes.data() + 20, 4u);
    bytes.resize(surface + 6u);
    Check(presentation::DecodeDds(bytes).status == presentation::DdsStatus::Truncated,
        "P8 accepted a missing last level-0 index");
    bytes.resize(surface - 1u);
    Check(presentation::DecodeDds(bytes).status == presentation::DdsStatus::Truncated,
        "P8 accepted an incomplete 256-entry palette");
}

void CheckResearchKnowledgeIcons()
{
    const fs::path root = "Dillen-Game/presentation";
    std::ifstream input(root.parent_path() / "common/technology.txt", std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    const auto parsed = syntax::ParseStructuredText(source);
    if (source.empty() || !parsed.Succeeded())
    {
        Check(false, "could not read the native research categories in common/technology.txt");
        return;
    }
    presentation::gui::GuiInterpreter gui;
    std::string error;
    if (!gui.LoadFile(root / "interface/country_technology.gfx", error))
    {
        Check(false, "could not load the research sprite bindings: " + error);
        return;
    }
    const std::map<std::string, std::uint64_t> p8Hashes = {
        {"icon_infantry_practical",       0xd9cd33a1b0307854ull},
        {"icon_infantry_practical_small", 0x89fff6901870f8e1ull},
        {"icon_infantry_theory",          0x4edcf80d35649e98ull},
        {"icon_infantry_theory_small",    0xe61f08afbe974ee7ull},
        {"icon_militia_practical",        0xafec1a2f2626366bull},
        {"icon_militia_practical_small",  0xb8d7f8da445c7129ull},
        {"icon_militia_theory",           0xe76220ddec640d8aull},
        {"icon_militia_theory_small",     0x94617a1fd8a02c38ull}
    };
    std::size_t theoretical = 0, practical = 0, pinned = 0;
    std::set<fs::path> paths;
    for (const auto& group : parsed.document.root.entries)
    {
        if (!group.key || !group.value || group.value->kind != syntax::NodeKind::Block
            || (group.key->text != "theoretical" && group.key->text != "practical"))
        {
            continue;
        }
        auto& count = group.key->text == "theoretical" ? theoretical : practical;
        for (const auto& category : group.value->entries)
        {
            if (category.key || !category.value || category.value->kind != syntax::NodeKind::Scalar)
            {
                Check(false, "non-scalar research category in common/technology.txt");
                continue;
            }
            ++count;
            for (const bool small : {false, true})
            {
                const auto sprite = "icon_" + std::string(category.value->scalar.text)
                    + (small ? "_small" : "");
                const auto path = gui.ResolveTexture(sprite, root);
                if (path.empty())
                {
                    Check(false, "missing native research sprite: " + sprite);
                    continue;
                }
                paths.insert(path.lexically_normal());
                const auto image = presentation::LoadDds(path.string());
                const auto extent = small ? 16u : 24u;
                Check(image && image.width == extent && image.height == extent
                        && image.rgba.size() == extent * extent * 4u,
                    sprite + " did not decode its native " + std::to_string(extent)
                        + "px surface: " + path.string() + " " + image.message);
                if (const auto found = p8Hashes.find(sprite); found != p8Hashes.end())
                {
                    ++pinned;
                    const auto hash = Fnv(image.rgba);
                    Check(hash == found->second, sprite + " level-0 RGBA hash "
                        + Hex(hash) + ", expected " + Hex(found->second));
                }
                if (sprite == "icon_infantry_practical")
                {
                    const std::array<std::uint8_t, 8> firstTwo = {26, 18, 13, 0, 39, 35, 33, 146};
                    Check(image.rgba.size() >= firstTwo.size()
                            && std::equal(firstTwo.begin(), firstTwo.end(), image.rgba.begin()),
                        "infantry_practical indices 0 and 4 lost their colour or palette alpha");
                }
            }
        }
    }
    Check(theoretical == 25 && practical == 23 && paths.size() == 96 && pinned == p8Hashes.size(),
        "expected both native icons for 25 theory and 23 practical categories, including eight P8 surfaces");
}

}

int main()
{
    // --- the real colour map, and BC2 pinned byte for byte -----------------
    const presentation::DdsImage map = presentation::LoadDds(kColormap.string());
    Check(static_cast<bool>(map), "colormap_no_shadow.dds did not load: "
        + map.message);
    if (map)
    {
        Check(map.width == 1872 && map.height == 720,
            "colormap_no_shadow.dds is not 1872x720");
        Check(map.rgba.size()
                == static_cast<std::size_t>(map.width) * map.height * 4u,
            "the decoded buffer is not width * height * 4");

        // BC2's output, pinned.
        //
        // The decoder grew BC1, BC3 and an uncompressed path, and BC2's block
        // loop was refactored to share them. The landmark checks below would
        // survive a small arithmetic change -- a rounding difference in the
        // interpolated palette, say -- and so would every other probe, while
        // the terrain base colour quietly shifted. This hash was taken from
        // the decoder BEFORE that refactor and must not move again without
        // somebody deciding it should.
        Check(Fnv(map.rgba) == 0x134e5b520f3af41full,
            "the BC2 decode of colormap_no_shadow.dds is now "
                + Hex(Fnv(map.rgba))
                + ", expected 134e5b520f3af41f -- BC2 output changed");

        // Same landmarks province_raster_import_probe trusts for land and
        // sea, read here as colour rather than as classification. This map
        // carries no water of its own -- HOI3 renders the ocean with a
        // separate system, and every open-water pixel here reads a uniform
        // near-white "nothing to paint" -- so the claim is not "the sea is
        // blue", it is the sharper one: open water is blank and dry land is
        // not, which is what makes it safe to paint land from this and leave
        // water to the layers that already handle it.
        const auto colourAt = [&](double longitude, double latitude)
        {
            const std::uint32_t x = static_cast<std::uint32_t>(
                (longitude + 180.0) / 360.0 * map.width);
            const std::uint32_t y = static_cast<std::uint32_t>(
                latitude * map.height);
            const std::size_t at =
                (static_cast<std::size_t>(y) * map.width + x) * 4u;
            return std::array<int, 3>{
                map.rgba[at], map.rgba[at + 1], map.rgba[at + 2]};
        };
        const auto isBlank = [](const std::array<int, 3>& rgb)
        {
            return rgb[0] > 235 && rgb[1] > 235 && rgb[2] > 235;
        };
        struct Spot
        {
            double longitude;
            double latitude;
            bool sea;
            const char* name;
        };
        const Spot spots[] = {
            {-150.0, 0.25, true, "the mid Pacific"},
            {-30.0, 0.50, true, "the mid Atlantic"},
            {100.0, 0.25, false, "inland Asia"},
            {-100.0, 0.30, false, "North America"},
            {15.0, 0.30, false, "the Sahara"},
        };
        for (const Spot& spot : spots)
        {
            const std::array<int, 3> rgb =
                colourAt(spot.longitude, spot.latitude);
            Check(isBlank(rgb) == spot.sea,
                std::string(spot.name) + " is rgb(" + std::to_string(rgb[0])
                    + "," + std::to_string(rgb[1]) + "," + std::to_string(rgb[2])
                    + "), which does not look "
                    + (spot.sea ? "blank" : "painted"));
        }
    }

    // --- BC2: hand-built blocks -------------------------------------------
    const std::array<std::uint8_t, 8> opaque = {
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::array<std::uint8_t, 8> clear = {};
    {
        // colour0 = pure 565 red, colour1 = pure 565 blue, indices all 0
        // (every pixel colour0), alpha all 0xF (opaque).
        const presentation::DdsImage image = presentation::DecodeDds(
            OneBlockDds("DXT3", 0xF800, 0x001F, 0x00000000u, opaque));
        Check(static_cast<bool>(image) && image.width == 4 && image.height == 4,
            "the one-block BC2 DDS did not decode");
        if (image)
        {
            Check(image.rgba[0] > 200 && image.rgba[1] < 20
                    && image.rgba[2] < 20 && image.rgba[3] == 255,
                "BC2 index 0 is not opaque red");
        }
    }
    {
        // indices all 1 (colour1 = pure blue), alpha all 0 (transparent).
        const presentation::DdsImage image = presentation::DecodeDds(
            OneBlockDds("DXT3", 0xF800, 0x001F, 0x55555555u, clear));
        Check(static_cast<bool>(image), "the second BC2 DDS did not decode");
        if (image)
        {
            Check(image.rgba[0] < 20 && image.rgba[2] > 200
                    && image.rgba[3] == 0,
                "BC2 index 1 is not transparent blue");
        }
    }
    {
        // Checked at a different pixel, to confirm the index bitfield is read
        // pixel by pixel rather than block by block.
        const presentation::DdsImage image = presentation::DecodeDds(
            OneBlockDds("DXT3", 0xF800, 0x001F, 0x55555555u, opaque));
        Check(static_cast<bool>(image), "the third BC2 DDS did not decode");
        if (image)
        {
            Check(image.rgba[4 * 4 * 2 + 0] < 20
                    && image.rgba[4 * 4 * 2 + 2] > 200,
                "BC2 index 1 is not colour1 at pixel (2,2)");
        }
    }

    // --- BC1: the two colour modes, which the endpoint order selects -------
    //
    // BC1 has no alpha block, so it encodes one-bit alpha by ordering its
    // endpoints: colour0 > colour1 means four interpolated colours and fully
    // opaque, colour0 <= colour1 means index 3 is transparent and the middle
    // colour is a half rather than a third. Both are checked because reading
    // only one mode would leave the other producing opaque black where the art
    // wanted a hole.
    {
        // colour0 (0xF800, red) > colour1 (0x001F, blue): four-colour mode.
        const presentation::DdsImage image = presentation::DecodeDds(
            OneBlockDds("DXT1", 0xF800, 0x001F, 0xFF000000u));
        Check(static_cast<bool>(image) && image.width == 4,
            "a BC1 DDS did not decode: " + image.message);
        if (image)
        {
            Check(First(image)[0] > 200 && First(image)[3] == 255,
                "BC1 four-colour index 0 is not opaque red, got "
                    + Show(First(image)));
            // Pixel 12 (row 3, col 0) has index 3 -> the second interpolated
            // colour, opaque in this mode.
            const std::size_t at = 12u * 4u;
            Check(image.rgba[at + 3] == 255,
                "BC1 index 3 is transparent in four-colour mode");
            Check(image.rgba[at + 2] > image.rgba[at],
                "BC1 index 3 is not the blue-weighted interpolation");
        }
    }
    {
        // colour0 (0x001F) < colour1 (0xF800): punch-through mode, index 3
        // transparent.
        const presentation::DdsImage image = presentation::DecodeDds(
            OneBlockDds("DXT1", 0x001F, 0xF800, 0xFF000000u));
        Check(static_cast<bool>(image), "a punch-through BC1 did not decode");
        if (image)
        {
            const std::size_t at = 12u * 4u;
            Check(image.rgba[at + 3] == 0,
                "BC1 index 3 is not transparent in punch-through mode -- a "
                "sprite's cut-out would draw as opaque black");
            Check(First(image)[3] == 255,
                "BC1 index 0 lost its opacity in punch-through mode");
        }
    }

    // --- BC3: the interpolated alpha ramp, both endpoint orders ------------
    {
        // a0 = 255 > a1 = 0, so the ramp is seven interpolated steps and
        // index 0/1 are the endpoints themselves. Alpha indices all 0.
        std::array<std::uint8_t, 8> alpha = {255, 0, 0, 0, 0, 0, 0, 0};
        const presentation::DdsImage image = presentation::DecodeDds(
            OneBlockDds("DXT5", 0xF800, 0x001F, 0x00000000u, alpha));
        Check(static_cast<bool>(image), "a BC3 DDS did not decode: "
            + image.message);
        if (image)
        {
            Check(First(image)[3] == 255,
                "BC3 alpha index 0 is not the first endpoint, got "
                    + Show(First(image)));
            Check(First(image)[0] > 200,
                "BC3 lost its colour block -- the colour bytes are at offset "
                "8, after the alpha block");
        }
    }
    {
        // Every alpha index 1 -> the second endpoint. 0x49 repeated gives
        // 001 001 001 ... in 3-bit fields.
        std::array<std::uint8_t, 8> alpha = {
            255, 0, 0x49, 0x92, 0x24, 0x49, 0x92, 0x24};
        const presentation::DdsImage image = presentation::DecodeDds(
            OneBlockDds("DXT5", 0xF800, 0x001F, 0x00000000u, alpha));
        Check(static_cast<bool>(image), "the second BC3 DDS did not decode");
        if (image)
        {
            Check(First(image)[3] == 0,
                "BC3 alpha index 1 is not the second endpoint, got "
                    + Show(First(image)));
        }
    }
    {
        // a0 = 0 <= a1 = 255: the six-step ramp, where index 6 is explicit 0
        // and index 7 explicit 255. Index 0 is still the first endpoint.
        std::array<std::uint8_t, 8> alpha = {0, 255, 0, 0, 0, 0, 0, 0};
        const presentation::DdsImage image = presentation::DecodeDds(
            OneBlockDds("DXT5", 0xF800, 0x001F, 0x00000000u, alpha));
        Check(static_cast<bool>(image), "the third BC3 DDS did not decode");
        if (image)
        {
            Check(First(image)[3] == 0,
                "BC3 six-step alpha index 0 is not the first endpoint");
        }
    }

    // --- uncompressed: one case per mask layout ---------------------------
    //
    // This is the two thirds of the GUI sprite corpus, and the masks are the
    // whole of what distinguishes its layouts. Each case writes the bytes a
    // real file would hold and states the colour they must produce.
    {
        // A8R8G8B8: the layout every uncompressed sprite in the corpus uses.
        // Little-endian, so the bytes on disk are B, G, R, A.
        const presentation::DdsImage image = presentation::DecodeDds(
            OnePixelDds(32, 0x00FF0000u, 0x0000FF00u, 0x000000FFu,
                0xFF000000u, {0x30, 0x20, 0x10, 0x80}));
        Check(static_cast<bool>(image), "A8R8G8B8 did not decode: "
            + image.message);
        if (image)
        {
            Check(First(image) == std::array<int, 4>{0x10, 0x20, 0x30, 0x80},
                "A8R8G8B8 decoded to " + Show(First(image))
                    + ", expected 16,32,48,128 -- the channel masks are being "
                      "read in the wrong order");
        }
    }
    {
        // A8B8G8R8: identical bytes, red and blue masks swapped. The output
        // MUST differ from the case above. This is the one pair that catches a
        // swizzle, and no real file in the corpus can catch it.
        const presentation::DdsImage image = presentation::DecodeDds(
            OnePixelDds(32, 0x000000FFu, 0x0000FF00u, 0x00FF0000u,
                0xFF000000u, {0x30, 0x20, 0x10, 0x80}));
        Check(static_cast<bool>(image), "A8B8G8R8 did not decode");
        if (image)
        {
            Check(First(image) == std::array<int, 4>{0x30, 0x20, 0x10, 0x80},
                "A8B8G8R8 decoded to " + Show(First(image))
                    + ", expected 48,32,16,128 -- swapping the red and blue "
                      "masks did not swap the output");
        }
    }
    {
        // X8R8G8B8: 32 bits, no alpha flag. The fourth byte is padding and
        // must read as opaque. Taking it as alpha would make every such
        // sprite invisible wherever the padding happens to be zero.
        const presentation::DdsImage image = presentation::DecodeDds(
            OnePixelDds(32, 0x00FF0000u, 0x0000FF00u, 0x000000FFu,
                0u, {0x30, 0x20, 0x10, 0x00}));
        Check(static_cast<bool>(image), "X8R8G8B8 did not decode");
        if (image)
        {
            Check(First(image) == std::array<int, 4>{0x10, 0x20, 0x30, 255},
                "X8R8G8B8 decoded to " + Show(First(image))
                    + ", expected 16,32,48,255 -- padding was taken as alpha");
        }
    }
    {
        // R8G8B8, 24 bits, three bytes per pixel and no alpha at all.
        const presentation::DdsImage image = presentation::DecodeDds(
            OnePixelDds(24, 0x00FF0000u, 0x0000FF00u, 0x000000FFu,
                0u, {0x30, 0x20, 0x10}));
        Check(static_cast<bool>(image), "R8G8B8 did not decode: "
            + image.message);
        if (image)
        {
            Check(First(image) == std::array<int, 4>{0x10, 0x20, 0x30, 255},
                "R8G8B8 decoded to " + Show(First(image)));
        }
    }
    {
        // R5G6B5. Full scale in each channel must reach 255, not 248 or 252 --
        // the same bit replication the BC1 colour endpoints use, which is why
        // a 16bpp surface and a block-compressed one agree on white.
        const presentation::DdsImage image = presentation::DecodeDds(
            OnePixelDds(16, 0xF800u, 0x07E0u, 0x001Fu, 0u, {0xFF, 0xFF}));
        Check(static_cast<bool>(image), "R5G6B5 did not decode: "
            + image.message);
        if (image)
        {
            Check(First(image) == std::array<int, 4>{255, 255, 255, 255},
                "R5G6B5 full scale decoded to " + Show(First(image))
                    + ", expected 255,255,255,255 -- the channels are not "
                      "being replicated up to eight bits");
        }
    }
    {
        // A1R5G5B5, the layout that breaks the usual two-shift replication
        // trick: a one-bit alpha must become 0 or 255, never 128.
        const presentation::DdsImage image = presentation::DecodeDds(
            OnePixelDds(16, 0x7C00u, 0x03E0u, 0x001Fu, 0x8000u,
                {0x00, 0x80}));
        Check(static_cast<bool>(image), "A1R5G5B5 did not decode");
        if (image)
        {
            Check(First(image)[3] == 255,
                "A1R5G5B5 with alpha set decoded alpha "
                    + std::to_string(First(image)[3])
                    + ", expected 255");
        }
    }
    {
        // Padded rows. DDSD_PITCH says the header's pitch is authoritative;
        // a 24bpp 2x2 surface padded to 8 bytes a row has to skip the pad or
        // every row after the first reads shifted.
        std::vector<std::uint8_t> bytes = Header(2, 2, 1);
        WriteU32(bytes.data() + 8, 0x8u);          // DDSD_PITCH
        WriteU32(bytes.data() + 20, 8u);           // pitch, vs 6 tight
        WriteU32(bytes.data() + 80, 0x40u);        // DDPF_RGB
        WriteU32(bytes.data() + 88, 24u);
        WriteU32(bytes.data() + 92, 0x00FF0000u);
        WriteU32(bytes.data() + 96, 0x0000FF00u);
        WriteU32(bytes.data() + 100, 0x000000FFu);
        const std::uint8_t rows[16] = {
            0x30, 0x20, 0x10, 0x30, 0x20, 0x10, 0xAA, 0xAA,  // row 0 + pad
            0x03, 0x02, 0x01, 0x03, 0x02, 0x01, 0xAA, 0xAA   // row 1 + pad
        };
        bytes.insert(bytes.end(), rows, rows + 16);
        const presentation::DdsImage image = presentation::DecodeDds(bytes);
        Check(static_cast<bool>(image), "a pitch-padded DDS did not decode: "
            + image.message);
        if (image)
        {
            const std::size_t second = (1u * 2u + 0u) * 4u;
            Check(image.rgba[second] == 0x01
                    && image.rgba[second + 1] == 0x02
                    && image.rgba[second + 2] == 0x03,
                "the second row of a pitch-padded DDS read "
                    + std::to_string(image.rgba[second]) + ","
                    + std::to_string(image.rgba[second + 1]) + ","
                    + std::to_string(image.rgba[second + 2])
                    + " -- the row padding was not skipped");
        }
    }

    CheckPaletteIndices();
    CheckResearchKnowledgeIcons();

    // --- a mip chain is read at level 0, not refused -----------------------
    {
        std::vector<std::uint8_t> bytes =
            OneBlockDds("DXT3", 0xF800, 0x001F, 0x00000000u, opaque);
        WriteU32(bytes.data() + 28, 3u);   // claim three levels
        // Two smaller levels' worth of bytes after level 0. They must be
        // ignored, not decoded into the surface.
        bytes.insert(bytes.end(), 32u, 0x5Au);
        const presentation::DdsImage image = presentation::DecodeDds(bytes);
        Check(static_cast<bool>(image) && image.width == 4 && image.height == 4,
            "a DDS with a mip chain was refused: " + image.message);
        if (image)
        {
            Check(First(image)[0] > 200 && First(image)[3] == 255,
                "level 0 of a mip chain did not decode to its own content");
        }
    }

    // --- refused, not half-handled ----------------------------------------
    {
        std::vector<std::uint8_t> dds(128, 0);
        dds[0] = 'X';
        Check(presentation::DecodeDds(dds).status
                == presentation::DdsStatus::NotDds,
            "a non-DDS file was accepted");
    }
    {
        // A cubemap's payload is six faces. Decoded as a 2D surface it yields
        // the +X face and looks like ordinary art -- so it is refused on the
        // caps bit, which the decoder previously claimed to check and did not.
        std::vector<std::uint8_t> dds =
            OneBlockDds("DXT3", 0, 0, 0, opaque);
        WriteU32(dds.data() + 112, 0x200u);
        Check(presentation::DecodeDds(dds).status
                == presentation::DdsStatus::UnsupportedFormat,
            "a DDS cubemap was accepted as a 2D surface");
    }
    {
        std::vector<std::uint8_t> dds =
            OneBlockDds("DXT3", 0, 0, 0, opaque);
        WriteU32(dds.data() + 112, 0x200000u);
        Check(presentation::DecodeDds(dds).status
                == presentation::DdsStatus::UnsupportedFormat,
            "a DDS volume texture was accepted as a 2D surface");
    }
    {
        std::vector<std::uint8_t> dds = Header(1, 1, 1);
        WriteU32(dds.data() + 80, 0x21u);
        WriteU32(dds.data() + 88, 16u);
        dds.resize(128u + 1024u + 2u);
        const presentation::DdsImage image = presentation::DecodeDds(dds);
        Check(image.status == presentation::DdsStatus::UnsupportedFormat
                && image.message.find("palette") != std::string::npos,
            "A8P8 with separate per-pixel alpha was accepted as P8");
        WriteU32(dds.data() + 80, 0x20u);
        Check(presentation::DecodeDds(dds).status == presentation::DdsStatus::UnsupportedFormat,
            "16-bit indices were accepted as P8");
    }
    for (const char* tag : {"DX10", "DXT2", "DXT4", "ATI2"})
    {
        std::vector<std::uint8_t> dds =
            OneBlockDds("DXT3", 0, 0, 0, opaque);
        for (int at = 0; at < 4; ++at)
        {
            dds[84 + static_cast<std::size_t>(at)] =
                static_cast<std::uint8_t>(tag[at]);
        }
        const presentation::DdsImage image = presentation::DecodeDds(dds);
        Check(image.status == presentation::DdsStatus::UnsupportedFormat,
            std::string("a ") + tag + " DDS was accepted");
        Check(image.message.find(tag) != std::string::npos
                || image.message.find("premultiplied") != std::string::npos
                || image.message.find("DX10") != std::string::npos,
            std::string("the refusal of ") + tag + " does not name it: "
                + image.message);
    }
    {
        std::vector<std::uint8_t> dds =
            OneBlockDds("DXT3", 0, 0, 0, opaque);
        dds.resize(dds.size() - 4);  // short one block
        Check(presentation::DecodeDds(dds).status
                == presentation::DdsStatus::Truncated,
            "a truncated DDS was accepted");
    }
    {
        // Uncompressed with no colour masks at all: nothing to extract, and
        // guessing a layout is exactly what this decoder refuses to do.
        const presentation::DdsImage image = presentation::DecodeDds(
            OnePixelDds(32, 0u, 0u, 0u, 0u, {0, 0, 0, 0}));
        Check(image.status == presentation::DdsStatus::UnsupportedFormat,
            "an uncompressed DDS with no channel masks was accepted");
    }
    {
        const presentation::DdsImage image = presentation::DecodeDds(
            OnePixelDds(8, 0xFFu, 0u, 0u, 0u, {0}));
        Check(image.status == presentation::DdsStatus::UnsupportedFormat,
            "an 8bpp uncompressed DDS was accepted");
    }

    // --- the whole GUI sprite corpus, decoded ------------------------------
    //
    // All real DDS files, including the P8 icons, must decode. The 34 PNG or
    // JPEG files named .dds are not DDS; AppleDouble sidecars are not images.
    {
        const fs::path corpus = "Dillen-Game/presentation/gfx";
        if (!fs::is_directory(corpus))
        {
            Check(false, "the GUI art corpus is missing at " + corpus.string());
        }
        else
        {
            std::size_t decoded = 0;
            std::size_t notImage = 0;
            std::vector<std::string> unexpected;
            for (const auto& entry : fs::recursive_directory_iterator(corpus))
            {
                if (!entry.is_regular_file())
                {
                    continue;
                }
                const fs::path& path = entry.path();
                std::string extension = path.extension().string();
                for (char& character : extension)
                {
                    character = static_cast<char>(
                        std::tolower(static_cast<unsigned char>(character)));
                }
                if (extension != ".dds"
                    || path.filename().string().rfind("._", 0) == 0)
                {
                    continue;
                }
                const presentation::DdsImage image =
                    presentation::LoadDds(path.string());
                if (image)
                {
                    ++decoded;
                    // A decode that "succeeded" into an empty or mis-sized
                    // buffer would still count above.
                    if (image.rgba.size()
                        != static_cast<std::size_t>(image.width)
                            * image.height * 4u
                        || image.width == 0)
                    {
                        unexpected.push_back(
                            path.filename().string() + ": decoded to a buffer "
                            "that is not width * height * 4");
                    }
                    continue;
                }
                if (image.status == presentation::DdsStatus::NotDds)
                {
                    ++notImage;
                }
                else
                {
                    unexpected.push_back(
                        path.filename().string() + ": " + image.message);
                }
            }
            Check(decoded == kCorpusDdsCount,
                "the corpus decoded " + std::to_string(decoded)
                    + " DDS files, expected " + std::to_string(kCorpusDdsCount));
            Check(notImage == 34u,
                std::to_string(notImage)
                    + " files carry a .dds extension without DDS magic,"
                      " expected 34");
            for (const std::string& problem : unexpected)
            {
                Check(false, "unexpected corpus failure -- " + problem);
            }
        }
    }

    if (failures != 0)
    {
        std::cerr << "dds image: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "DDS image: passed (colormap " << map.width << "x"
              << map.height << " pinned, BC1/BC2/BC3 and six uncompressed "
              << "layouts, 96 research icons including eight pinned P8 surfaces, "
              << kCorpusDdsCount << " corpus files decoded)\n";
    return 0;
}
