#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace dillen::adapter {

// The terrain a corpus's `terrain.txt` describes, reduced to what a map needs.
//
// HOI3's terrain.txt has two parts. `categories` names a small set of terrain
// kinds -- ocean, mountain, forest, ... -- each with a display `color` and
// gameplay numbers this layer ignores. Then a long list of tile definitions
// each pins one `terrain.bmp` palette index to a category. Compose the two and
// every index in the bitmap resolves to a category and a colour.
//
// It is parsed here, in the generic importer, rather than in the HOI3 tree:
// the format is Paradox's plain key/value and the output is a lookup table,
// with nothing game-specific surviving. A corpus with no terrain.txt simply
// does not call this.

struct TerrainCategory
{
    std::string name;
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
    bool isWater = false;
};

struct TerrainDefinitions
{
    // Ordered as terrain.txt lists them, so the id a raster carries is stable
    // across runs. `ocean` is conventionally first; nothing here requires it.
    std::vector<TerrainCategory> categories;

    // terrain.bmp palette index -> position in `categories`, or -1 for an
    // index no tile definition claimed. HOI3's frame colour (254 is ocean,
    // 255 is off-map in some corpora) and any gap fall here.
    std::array<std::int16_t, 256> categoryByIndex{};

    std::int16_t CategoryAt(std::uint8_t index) const noexcept
    {
        return categoryByIndex[index];
    }

    // The position of the water category, or -1 if none is marked is_water.
    std::int16_t WaterCategory() const noexcept
    {
        for (std::size_t at = 0; at < categories.size(); ++at)
        {
            if (categories[at].isWater)
            {
                return static_cast<std::int16_t>(at);
            }
        }
        return -1;
    }

    explicit operator bool() const noexcept
    {
        return !categories.empty();
    }
};

// Parses `terrain.txt`. Returns false and sets `message` on a malformed file
// or one with no `categories` block; an index no tile claims is not an error,
// it is left as -1.
bool ParseTerrainDefinitions(
    const std::filesystem::path& path,
    TerrainDefinitions& out,
    std::string& message
);

}
