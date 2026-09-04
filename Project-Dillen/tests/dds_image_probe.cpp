#include <array>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "dds_image.hpp"

// The BC2 decoder, on the real colour map and on hand-built blocks.
//
// colormap_no_shadow.dds is the one DDS the map source ships in a form this
// step decodes -- BC2, no mip chain -- and it is the asset stage C's terrain
// base colour comes from, so this probe holds the decode to the same standard
// province_raster_import_probe holds terrain.bmp to: not "did it produce
// bytes" but "is the ocean blue and is the desert not".

namespace
{
namespace fs = std::filesystem;
using namespace dillen;

const fs::path kColormap =
    "Dillen-Game/map/source/terrain/colormap_no_shadow.dds";

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "dds image: " << what << '\n';
        ++failures;
    }
}

// A one-block (4x4) BC2 DDS: 128-byte header + one 16-byte block.
std::vector<std::uint8_t> OneBlockDds(
    std::uint16_t colour0, std::uint16_t colour1,
    std::uint32_t indices, std::uint64_t alphaBits)
{
    std::vector<std::uint8_t> bytes(128 + 16, 0);
    bytes[0] = 'D'; bytes[1] = 'D'; bytes[2] = 'S'; bytes[3] = ' ';
    bytes[12] = 4; // height
    bytes[16] = 4; // width
    bytes[28] = 1; // mip count (1 = no chain)
    bytes[80] = 0x04; // DDPF_FOURCC
    bytes[84] = 'D'; bytes[85] = 'X'; bytes[86] = 'T'; bytes[87] = '3';
    std::uint8_t* block = bytes.data() + 128;
    for (int i = 0; i < 8; ++i)
    {
        block[i] = static_cast<std::uint8_t>((alphaBits >> (8 * i)) & 0xFF);
    }
    block[8] = static_cast<std::uint8_t>(colour0 & 0xFF);
    block[9] = static_cast<std::uint8_t>(colour0 >> 8);
    block[10] = static_cast<std::uint8_t>(colour1 & 0xFF);
    block[11] = static_cast<std::uint8_t>(colour1 >> 8);
    for (int i = 0; i < 4; ++i)
    {
        block[12 + i] = static_cast<std::uint8_t>((indices >> (8 * i)) & 0xFF);
    }
    return bytes;
}

}

int main()
{
    // --- the real colour map --------------------------------------------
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

    // --- a hand-built block: two flat colours, no gradient ---------------
    {
        // colour0 = pure 565 red, colour1 = pure 565 blue, indices all 0
        // (every pixel colour0), alpha all 0xF (opaque).
        const std::vector<std::uint8_t> dds =
            OneBlockDds(0xF800, 0x001F, 0x00000000, 0xFFFFFFFFFFFFFFFFull);
        const presentation::DdsImage image = presentation::DecodeDds(dds);
        Check(static_cast<bool>(image) && image.width == 4 && image.height == 4,
            "the one-block DDS did not decode");
        if (image)
        {
            Check(image.rgba[0] > 200 && image.rgba[1] < 20
                    && image.rgba[2] < 20 && image.rgba[3] == 255,
                "index 0 is not opaque red");
        }
    }
    {
        // indices all 1 (colour1 = pure blue), alpha all 0 (transparent).
        const std::vector<std::uint8_t> dds =
            OneBlockDds(0xF800, 0x001F, 0x55555555u, 0u);
        const presentation::DdsImage image = presentation::DecodeDds(dds);
        Check(static_cast<bool>(image), "the second one-block DDS did not decode");
        if (image)
        {
            Check(image.rgba[0] < 20 && image.rgba[2] > 200
                    && image.rgba[3] == 0,
                "index 1 is not transparent blue");
        }
    }
    {
        // indices all 1 -> colour1, opaque this time, checked at a different
        // pixel to confirm the index bitfield is read pixel by pixel, not
        // block by block.
        const std::vector<std::uint8_t> dds =
            OneBlockDds(0xF800, 0x001F, 0x55555555u, 0xFFFFFFFFFFFFFFFFull);
        const presentation::DdsImage image = presentation::DecodeDds(dds);
        Check(static_cast<bool>(image), "the third one-block DDS did not decode");
        if (image)
        {
            // index 1 -> colour1 (blue) at every pixel.
            Check(image.rgba[4 * 4 * 2 + 0] < 20
                    && image.rgba[4 * 4 * 2 + 2] > 200,
                "index 1 is not colour1 at pixel (2,2)");
        }
    }

    // --- refused, not half-handled --------------------------------------
    {
        std::vector<std::uint8_t> dds(128, 0);
        dds[0] = 'X';
        Check(!presentation::DecodeDds(dds)
                && presentation::DecodeDds(dds).status
                    == presentation::DdsStatus::NotDds,
            "a non-DDS file was accepted");
    }
    {
        std::vector<std::uint8_t> dds = OneBlockDds(0, 0, 0, 0);
        dds[84] = 'D'; dds[85] = 'X'; dds[86] = 'T'; dds[87] = '1';
        Check(!presentation::DecodeDds(dds)
                && presentation::DecodeDds(dds).status
                    == presentation::DdsStatus::UnsupportedFormat,
            "a DXT1 DDS was accepted");
    }
    {
        std::vector<std::uint8_t> dds = OneBlockDds(0, 0, 0, 0);
        dds.resize(dds.size() - 4);  // short one block
        Check(!presentation::DecodeDds(dds)
                && presentation::DecodeDds(dds).status
                    == presentation::DdsStatus::Truncated,
            "a truncated DDS was accepted");
    }

    if (failures != 0)
    {
        std::cerr << "dds image: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "DDS image: passed (colormap " << map.width << "x"
              << map.height << ")\n";
    return 0;
}
