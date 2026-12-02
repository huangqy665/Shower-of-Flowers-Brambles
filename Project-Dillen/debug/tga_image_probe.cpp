#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "tga_image.hpp"

// The TGA decoder, on the real terrain source and on hand-built streams.
//
// The corpus files check the common path -- a 12 MB uncompressed 24-bit sheet
// and a small 32-bit alpha map, the two forms HOI3's map ships. The synthetic
// streams check the parts a real file happens not to exercise: RLE packets,
// the bottom-up default, and every truncation the decoder must refuse rather
// than read past.

namespace
{
namespace fs = std::filesystem;
using namespace dillen;

const fs::path kTerrainRoot = "Dillen-Game/map/source/terrain";

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "tga image: " << what << '\n';
        ++failures;
    }
}

// An 18-byte TGA header for `width` x `height`, `depth` bpp, image type
// `type`, bottom-up.
std::vector<std::uint8_t> Header(std::uint16_t width, std::uint16_t height,
                                 std::uint8_t depth, std::uint8_t type)
{
    return {
        0, 0, type, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        static_cast<std::uint8_t>(width & 0xFF),
        static_cast<std::uint8_t>(width >> 8),
        static_cast<std::uint8_t>(height & 0xFF),
        static_cast<std::uint8_t>(height >> 8),
        depth, 0
    };
}

}

int main()
{
    // --- the real terrain sheet -------------------------------------------
    const presentation::TgaImage sheet =
        presentation::LoadTga((kTerrainRoot / "texturesheet.tga").string());
    Check(static_cast<bool>(sheet),
        "texturesheet.tga did not load: " + sheet.message);
    if (sheet)
    {
        Check(sheet.width == 2048 && sheet.height == 2048,
            "texturesheet.tga is not 2048x2048");
        Check(sheet.rgba.size()
                == static_cast<std::size_t>(sheet.width) * sheet.height * 4u,
            "the decoded buffer is not width * height * 4");
        std::uint64_t rs = 0;
        std::uint64_t gs = 0;
        std::uint64_t bs = 0;
        const std::size_t step = 4u * 997u;
        std::uint64_t n = 0;
        for (std::size_t at = 0; at + 3 < sheet.rgba.size(); at += step)
        {
            rs += sheet.rgba[at];
            gs += sheet.rgba[at + 1];
            bs += sheet.rgba[at + 2];
            ++n;
        }
        // The sheet is a khaki luminance pattern -- warm, and not flat grey.
        Check(n > 0 && rs / n > gs / n && gs / n > bs / n,
            "texturesheet.tga is not the warm pattern it should be");
    }

    const presentation::TgaImage alpha =
        presentation::LoadTga((kTerrainRoot / "terrainalpha.tga").string());
    Check(static_cast<bool>(alpha),
        "terrainalpha.tga did not load: " + alpha.message);
    if (alpha)
    {
        Check(alpha.width == 256 && alpha.height == 256,
            "terrainalpha.tga is not 256x256");
        bool varyingAlpha = false;
        for (std::size_t at = 3; at + 4 < alpha.rgba.size(); at += 4u * 251u)
        {
            if (alpha.rgba[at] != alpha.rgba[3])
            {
                varyingAlpha = true;
                break;
            }
        }
        Check(varyingAlpha, "terrainalpha.tga has no alpha variation");
    }

    // --- a hand-built uncompressed 2x2, bottom-up -----------------------
    {
        std::vector<std::uint8_t> tga = Header(2, 2, 24, 2);
        // BGR, bottom row first: (row1) red, green   (row0) blue, white
        const std::uint8_t body[] = {
            0, 0, 255,   0, 255, 0,
            255, 0, 0,   255, 255, 255
        };
        tga.insert(tga.end(), std::begin(body), std::end(body));
        const presentation::TgaImage image = presentation::DecodeTga(tga);
        Check(static_cast<bool>(image) && image.width == 2 && image.height == 2,
            "the 2x2 uncompressed TGA did not decode");
        if (image)
        {
            // Output top row (y=0) is the file's LAST row: blue, white.
            Check(image.rgba[0] == 0 && image.rgba[1] == 0
                    && image.rgba[2] == 255 && image.rgba[3] == 255,
                "the top-left pixel is not blue -- the row order is wrong");
            // Output bottom row (y=1) is the file's FIRST row: red, green.
            Check(image.rgba[8] == 255 && image.rgba[9] == 0
                    && image.rgba[10] == 0,
                "the bottom-left pixel is not red -- rows not flipped");
            Check(image.rgba[13] == 255,
                "the bottom-right pixel is not green");
        }
    }

    // --- an RLE stream: one run of 3, then two literals ---------------
    {
        std::vector<std::uint8_t> tga = Header(5, 1, 24, 10);
        const std::uint8_t body[] = {
            0x82, 10, 20, 30,          // run: 3x (B=10,G=20,R=30)
            0x01, 40, 50, 60, 70, 80, 90  // literal: 2 pixels
        };
        tga.insert(tga.end(), std::begin(body), std::end(body));
        const presentation::TgaImage image = presentation::DecodeTga(tga);
        Check(static_cast<bool>(image) && image.width == 5,
            "the RLE TGA did not decode");
        if (image)
        {
            Check(image.rgba[0] == 30 && image.rgba[1] == 20
                    && image.rgba[2] == 10,
                "the RLE run did not expand to the right colour");
            Check(image.rgba[2 * 4 + 0] == 30,
                "the RLE run is the wrong length");
            Check(image.rgba[3 * 4 + 0] == 60 && image.rgba[4 * 4 + 0] == 90,
                "the RLE literals did not follow the run");
        }
    }

    // --- truncation is refused, not read past ------------------------
    {
        std::vector<std::uint8_t> tga = Header(4, 4, 24, 2);
        tga.resize(tga.size() + 10);  // far short of 4*4*3
        const presentation::TgaImage image = presentation::DecodeTga(tga);
        Check(!image && image.status == presentation::TgaStatus::Truncated,
            "a truncated uncompressed TGA was accepted");
    }
    {
        std::vector<std::uint8_t> tga = Header(8, 1, 24, 10);
        tga.push_back(0xFF);  // a run header claiming 128 pixels, no data
        const presentation::TgaImage image = presentation::DecodeTga(tga);
        Check(!image && image.status == presentation::TgaStatus::Truncated,
            "a truncated RLE TGA was accepted");
    }
    {
        std::vector<std::uint8_t> tga = Header(2, 2, 16, 2);
        const presentation::TgaImage image = presentation::DecodeTga(tga);
        Check(!image
                && image.status == presentation::TgaStatus::UnsupportedDepth,
            "a 16-bit TGA was accepted");
    }

    {
        auto indexed = Header(2, 1, 8, 1);
        indexed[1] = 1;
        indexed[3] = 5;
        indexed[5] = 2;
        indexed[7] = 24;
        indexed.insert(indexed.end(), {30, 20, 10, 60, 50, 40, 5, 6});
        const auto decoded = presentation::DecodeTga(indexed);
        Check(decoded && decoded.rgba == std::vector<std::uint8_t>{10, 20, 30, 255, 40, 50, 60, 255},
            "indexed portrait did not respect the palette origin or BGR order");
        indexed[2] = 9;
        indexed[indexed.size() - 2] = 0x81;
        const auto repeated = presentation::DecodeTga(indexed);
        Check(repeated && repeated.rgba == std::vector<std::uint8_t>{40, 50, 60, 255, 40, 50, 60, 255},
            "indexed RLE portrait did not repeat its palette entry");
        indexed.back() = 4;
        Check(!presentation::DecodeTga(indexed), "invalid portrait palette index was accepted");
    }
    if (failures != 0)
    {
        std::cerr << "tga image: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "TGA image: passed (texturesheet " << sheet.width << "x"
              << sheet.height << ", terrainalpha " << alpha.width << "x"
              << alpha.height << ")\n";
    return 0;
}
