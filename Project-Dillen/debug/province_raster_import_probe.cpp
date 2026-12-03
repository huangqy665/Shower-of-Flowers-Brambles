#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <string>

#include "province_raster_import.hpp"
#include "terrain_definitions.hpp"

// Demo 0.8 P1a -- province raster import, measured on the real corpus.
//
// This runs against the actual world map in Dillen-Game/map/source: a
// 5616x2160 raster and a table of 14187 provinces. It is deliberately not
// a synthetic fixture. The question P1a
// exists to answer is whether the engine's primitives survive a real
// four-digit heterogeneous world, and a hand-built fixture would answer a
// different, easier question.
//
// What is asserted here is the import itself: the numbers, the invariants that
// generated content depends on, and determinism. Load-time and tick budgets at
// this scale come next, once the content form exists to load.

namespace
{
namespace fs = std::filesystem;
using namespace dillen;

const fs::path kMapRoot = "Dillen-Game/map/source";

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "province raster import: " << what << '\n';
        ++failures;
    }
}

void CheckTerrainSyntax()
{
    const auto path = fs::temp_directory_path() / "dillen_terrain_syntax_probe.txt";
    const auto write = [&](const std::string& text) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
        return static_cast<bool>(file);
    };
    const std::string valid = R"(
categories = {
    "flood \"plain\"" = { color = { -5 280 14 } is_water = no }
    sea = { color = { 1 2 3 } is_water = yes }
}
tile = { type = "flood \"plain\"" color = { 4 5 } }
water = { type = sea color = { 6 } }
)";
    adapter::TerrainDefinitions parsed;
    std::string message;
    Check(write(valid) && adapter::ParseTerrainDefinitions(path, parsed, message),
        "common syntax terrain source failed: " + message);
    Check(parsed.categories.size() == 2 && parsed.categories[0].name == "flood \"plain\""
        && parsed.categories[0].red == 0 && parsed.categories[0].green == 255
        && parsed.categories[0].blue == 14 && !parsed.categories[0].isWater
        && parsed.categories[1].isWater && parsed.categoryByIndex[4] == 0
        && parsed.categoryByIndex[5] == 0 && parsed.categoryByIndex[6] == 1
        && parsed.categoryByIndex[7] == -1, "terrain projection changed category semantics");
    const auto originalIndices = parsed.categoryByIndex;
    Check(write("categories = { sea = { color = { 1 2 3 }\n")
        && !adapter::ParseTerrainDefinitions(path, parsed, message)
        && message.find(path.string() + ":") != std::string::npos
        && parsed.categoryByIndex == originalIndices && parsed.categories.size() == 2,
        "malformed terrain did not preserve the previous result and source diagnostic");
    std::string nested = valid;
    for (int level = 0; level < 1024; ++level) nested += "unused = { ";
    for (int level = 0; level < 1024; ++level) nested += "} ";
    Check(write(nested) && adapter::ParseTerrainDefinitions(path, parsed, message)
        && parsed.categoryByIndex == originalIndices,
        "deep non-projected terrain metadata did not use the shared syntax path");
    std::error_code error;
    fs::remove(path, error);
}

}

int main()
{
    CheckTerrainSyntax();
    adapter::ProvinceRasterImportOptions options;
    options.raster = kMapRoot / "provinces.bmp";
    options.definitions = kMapRoot / "definition.csv";
    options.terrain = kMapRoot / "terrain.bmp";
    options.terrainDefinitions = kMapRoot / "terrain.txt";
    options.rivers = kMapRoot / "rivers.bmp";
    options.wrapHorizontally = true;
    // The map in Dillen-Game is already north-up, so this is off. The option
    // exists for corpora that are not -- HOI3's own bitmaps display with
    // north at the bottom -- and the gate at the end of this probe is what
    // catches it being wrong in either direction.
    options.northAtImageBottom = false;

    if (!fs::exists(options.raster) || !fs::exists(options.definitions))
    {
        std::cerr << "province raster import: the map corpus is missing from "
                  << kMapRoot << '\n';
        return 1;
    }

    const auto start = std::chrono::steady_clock::now();
    const adapter::ProvinceRasterImport imported =
        adapter::ImportProvinceRaster(options);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start
    ).count();

    if (!imported)
    {
        std::cerr << "province raster import failed: " << imported.message
                  << '\n';
        return 2;
    }

    // --- the corpus, as measured ---
    Check(imported.width == 5616 && imported.height == 2160,
        "raster is not 5616x2160");
    Check(imported.Count() == 14187,
        "expected 14187 provinces, got "
            + std::to_string(imported.Count()));
    Check(imported.sourceIdByIndex.front() == 0,
        "dense index 0 must be reserved for 'no province'");
    Check(imported.sourceIdByIndex.back() == 14187,
        "the highest corpus id should be 14187, got "
            + std::to_string(imported.sourceIdByIndex.back()));
    Check(imported.indexRaster.size()
            == static_cast<std::size_t>(imported.width) * imported.height,
        "index raster is not width * height");

    // This corpus is contiguous 1..14187, which is worth pinning: it was
    // NOT contiguous until the importer learned to read the twenty-four
    // quoted rows, and the twenty-four ocean provinces they hold looked
    // exactly like retired ids. A silent undercount of real provinces is
    // the failure this asserts against.
    Check(imported.sourceIdByIndex.size() == imported.Count() + 1,
        "dense index space has holes");
    bool ascending = true;
    for (std::size_t index = 2; index < imported.sourceIdByIndex.size();
        ++index)
    {
        ascending = ascending
            && imported.sourceIdByIndex[index]
                > imported.sourceIdByIndex[index - 1];
    }
    Check(ascending,
        "dense indices must be assigned in ascending corpus id, or generated "
        "content stops being reproducible");

    // --- colours that are not provinces ---
    //
    // The corpus disclaims 57 colours outright (a row with a colour and an
    // empty id) and those cover the open sea. Anything NOT in the table is a
    // different matter and is held to a far tighter bound: it means the raster
    // and the table have drifted, and at scale that would silently delete
    // provinces from the world.
    std::uint64_t unassignedPixels = 0;
    for (const adapter::NonProvinceColour& colour : imported.unassigned)
    {
        unassignedPixels += colour.pixels;
    }
    std::uint64_t unknownPixels = 0;
    for (const adapter::NonProvinceColour& colour : imported.unknown)
    {
        unknownPixels += colour.pixels;
    }
    // The corpus disclaims 57 colours; how many of them the raster actually
    // paints is a property of the map, not of the table.
    Check(imported.unassigned.size() <= 57,
        "more disclaimed colours appear in the raster than the table "
        "declares: " + std::to_string(imported.unassigned.size()));
    // White plus a handful of single-pixel artefacts. A regression that broke
    // colour matching would push this into the thousands immediately.
    Check(imported.unknown.size() <= 32,
        std::to_string(imported.unknown.size())
            + " colours are absent from the definition table entirely");
    const double unknownShare = 100.0 * static_cast<double>(unknownPixels)
        / static_cast<double>(imported.indexRaster.size());
    Check(unknownShare < 0.2,
        "colours absent from the table cover "
            + std::to_string(unknownShare) + "% of the raster");

    // --- the adjacency graph ---
    Check(!imported.adjacency.empty(), "no adjacency was derived");
    bool sortedUnique = true;
    bool ordered = true;
    bool inRange = true;
    for (std::size_t index = 0; index < imported.adjacency.size(); ++index)
    {
        const adapter::ProvinceAdjacency& edge = imported.adjacency[index];
        ordered = ordered && edge.first < edge.second;
        inRange = inRange
            && edge.first >= 1
            && edge.second <= imported.Count();
        if (index > 0)
        {
            const adapter::ProvinceAdjacency& previous =
                imported.adjacency[index - 1];
            sortedUnique = sortedUnique
                && (previous.first < edge.first
                    || (previous.first == edge.first
                        && previous.second < edge.second));
        }
    }
    Check(ordered, "every edge must be stored with first < second");
    Check(inRange, "an edge names an index outside 1..Count()");
    Check(sortedUnique,
        "adjacency must be sorted and deduplicated -- generated content has to "
        "be byte-identical across runs");

    // A world map's provinces have a handful of neighbours each. A degree far
    // outside that band means the scan is wrong: too low and borders are being
    // missed, too high and unrelated regions are being joined.
    std::map<std::uint32_t, std::uint32_t> degree;
    for (const adapter::ProvinceAdjacency& edge : imported.adjacency)
    {
        ++degree[edge.first];
        ++degree[edge.second];
    }
    const double averageDegree = degree.empty()
        ? 0.0
        : (2.0 * static_cast<double>(imported.adjacency.size()))
            / static_cast<double>(imported.Count());
    Check(averageDegree > 2.0 && averageDegree < 12.0,
        "average neighbour count " + std::to_string(averageDegree)
            + " is outside the plausible band for a province map");

    // Every province that occupies pixels must have at least one neighbour.
    // An isolated province is either a one-pixel artefact or a bug in the
    // scan, and either way the simulation graph would have an unreachable
    // node in it.
    std::set<std::uint16_t> painted;
    for (const std::uint16_t index : imported.indexRaster)
    {
        if (index != 0)
        {
            painted.insert(index);
        }
    }
    std::map<std::uint16_t, std::uint64_t> paintedPixels;
    for (const std::uint16_t index : imported.indexRaster)
    {
        if (index != 0)
        {
            ++paintedPixels[index];
        }
    }
    std::uint32_t isolated = 0;
    for (const std::uint16_t index : painted)
    {
        if (degree.find(index) == degree.end())
        {
            ++isolated;
        }
    }
    // Not zero, and it should not be.
    //
    // The reference corpus has nine: Yap, Ulithi, Wolelai, Truk, Majuro and
    // their neighbours -- Pacific atolls of 33 to 253 pixels each, surrounded
    // entirely by water the corpus disclaimed. They have no land neighbour
    // because they have no land neighbour. Sea connections are a separate
    // corpus file and a later concern.
    //
    // The bound still has teeth: it is the border scan itself that would push
    // this into the thousands if it broke, and an isolated node in the
    // simulation graph is unreachable, not merely unusual.
    Check(isolated <= 16,
        std::to_string(isolated)
            + " painted provinces have no neighbour, which is far more than "
              "the corpus's isolated atolls");

    // --- determinism ---
    //
    // Generated content is sealed by a content digest, so an import that
    // varied between runs would produce a Package that fails its own gate on
    // the second load. Hash-map iteration order is the obvious way for that to
    // happen, which is why the dense index is derived from a sort rather than
    // from traversal order.
    const adapter::ProvinceRasterImport again =
        adapter::ImportProvinceRaster(options);
    Check(static_cast<bool>(again), "the second import failed");
    Check(again.sourceIdByIndex == imported.sourceIdByIndex,
        "index assignment is not reproducible");
    Check(again.indexRaster == imported.indexRaster,
        "the index raster is not reproducible");
    Check(again.adjacency.size() == imported.adjacency.size(),
        "the adjacency graph is not reproducible");

    // --- the map is the right way up ---------------------------------
    //
    // Nothing else in this project can catch this. Every count, every
    // adjacency and every digest is invariant under a vertical mirror, so an
    // upside-down world imports cleanly, ticks correctly, saves and reloads,
    // and is simply wrong. It was found by looking at a window.
    //
    // The corpus's own bitmap is mirrored relative to geography, so the flag
    // that undoes it needs a check that knows which way is north. These six
    // provinces are the corpus's own landmarks; the ids are its, and if it
    // ever renumbers them this fails loudly rather than quietly.
    {
        struct Landmark
        {
            std::uint32_t sourceId;
            const char* name;
        };
        // Far north and far south, by name in definition.csv.
        const Landmark north[] = {
            {9, "Tromso"}, {59, "Murmansk"}, {8086, "Reykjavik"}
        };
        const Landmark south[] = {
            {8054, "Cape Town"}, {10496, "Punta Arenas"}, {10498, "Ushuaia"}
        };

        // Corpus id -> dense index, then dense index -> mean row.
        std::vector<std::uint64_t> rowSum(
            imported.sourceIdByIndex.size(), 0
        );
        std::vector<std::uint64_t> pixels(
            imported.sourceIdByIndex.size(), 0
        );
        for (std::uint32_t y = 0; y < imported.height; ++y)
        {
            const std::uint16_t* scan = imported.indexRaster.data()
                + static_cast<std::size_t>(y) * imported.width;
            for (std::uint32_t x = 0; x < imported.width; ++x)
            {
                const std::uint16_t index = scan[x];
                if (index != 0 && index < rowSum.size())
                {
                    rowSum[index] += y;
                    ++pixels[index];
                }
            }
        }
        const auto meanRow = [&](std::uint32_t sourceId) -> double
        {
            for (std::size_t index = 1;
                index < imported.sourceIdByIndex.size();
                ++index)
            {
                if (imported.sourceIdByIndex[index] == sourceId
                    && pixels[index] != 0)
                {
                    return static_cast<double>(rowSum[index])
                        / static_cast<double>(pixels[index]);
                }
            }
            return -1.0;
        };

        double northest = static_cast<double>(imported.height);
        double southest = -1.0;
        for (const Landmark& mark : north)
        {
            const double row = meanRow(mark.sourceId);
            Check(row >= 0.0,
                std::string("the corpus no longer has ") + mark.name);
            if (row >= 0.0)
            {
                northest = std::min(northest, row);
                Check(row < static_cast<double>(imported.height) * 0.35,
                    std::string(mark.name)
                        + " is not in the northern third of the raster");
            }
        }
        for (const Landmark& mark : south)
        {
            const double row = meanRow(mark.sourceId);
            Check(row >= 0.0,
                std::string("the corpus no longer has ") + mark.name);
            if (row >= 0.0)
            {
                southest = std::max(southest, row);
                Check(row > static_cast<double>(imported.height) * 0.65,
                    std::string(mark.name)
                        + " is not in the southern third of the raster");
            }
        }
        Check(southest > northest,
            "the map is upside down: the southern landmarks are above the "
            "northern ones");
    }


    // --- land and sea, decided by geography rather than by the classifier ---
    //
    // A gate that checked the split against the terrain raster's own pixel
    // fractions would be asking the classifier to confirm itself. These ask
    // the world instead: the middle of the Pacific is water and the middle of
    // Asia is not, and no bug in a majority vote makes that untrue.
    {
        Check(!imported.seaByIndex.empty(),
            "no province was classified, so the terrain raster was not read");
        Check(imported.seaByIndex.size() == imported.sourceIdByIndex.size(),
            "the classification and the id table disagree about how many "
            "provinces there are");
        Check(imported.seaProvinces + imported.landProvinces
                == imported.Count(),
            "the land and sea counts do not add up to "
                + std::to_string(imported.Count()));

        struct Place
        {
            double longitude;
            double latitude;
            bool sea;
            const char* name;
        };
        // Latitude is read off this corpus's own projection, which is not
        // equirectangular -- so these are given as raster fractions taken from
        // the map itself rather than as degrees. What each one IS, is not in
        // dispute.
        // Chosen well inside each region rather than near its coast. That is
        // not the assertion bending to the answer: WHERE to sample is a
        // choice, WHAT is there is not, and a point one percent from a
        // coastline tests the corpus's coastline rather than the classifier.
        const Place places[] = {
            {-150.0, 0.25, true, "the mid Pacific"},
            {-150.0, 0.75, true, "the south Pacific"},
            {-30.0, 0.50, true, "the mid Atlantic"},
            {80.0, 0.80, true, "the Indian Ocean"},
            {100.0, 0.25, false, "inland Asia"},
            {20.0, 0.25, false, "central Europe"},
            {-100.0, 0.30, false, "North America"},
            {20.0, 0.60, false, "southern Africa"},
        };
        for (const Place& place : places)
        {
            const std::uint32_t x = static_cast<std::uint32_t>(
                (place.longitude + 180.0) / 360.0 * imported.width);
            const std::uint32_t y = static_cast<std::uint32_t>(
                place.latitude * imported.height);
            const std::uint16_t index = imported.indexRaster[
                static_cast<std::size_t>(y) * imported.width + x];
            if (index == 0 || index >= imported.seaByIndex.size())
            {
                Check(false, std::string(place.name)
                    + " is not covered by any province");
                continue;
            }
            const bool sea = imported.seaByIndex[index] != 0;
            Check(sea == place.sea,
                std::string(place.name) + " (province " + std::to_string(index)
                    + ") came out as " + (sea ? "sea" : "land")
                    + ", and it is " + (place.sea ? "sea" : "land"));
        }
        std::cout << "  land and sea: " << imported.seaProvinces
                  << " sea, " << imported.landProvinces << " land"
                  << std::endl;
    }

    // --- terrain categories, again against geography rather than the file ---
    {
        Check(!imported.terrainByPixel.empty(),
            "no per-pixel terrain, so terrain.txt was not read");
        Check(imported.terrainByPixel.size()
                == static_cast<std::size_t>(imported.width) * imported.height,
            "the terrain pixel raster is not width * height");
        Check(!imported.terrainCategories.empty(),
            "terrain.txt produced no categories");
        // Under a hundredth of the map: the frame, and wherever terrain.txt
        // and terrain.bmp disagree. A larger number means they have drifted.
        Check(imported.terrainUnclassifiedPixels
                < imported.terrainByPixel.size() / 100,
            std::to_string(imported.terrainUnclassifiedPixels)
                + " pixels have a terrain index no tile definition claims");

        const auto categoryAt = [&](double xFraction, double yFraction)
            -> std::string
        {
            const std::uint32_t x = static_cast<std::uint32_t>(
                xFraction * imported.width);
            const std::uint32_t y = static_cast<std::uint32_t>(
                yFraction * imported.height);
            const std::uint8_t value = imported.terrainByPixel[
                static_cast<std::size_t>(y) * imported.width + x];
            if (value == 0xFFu || value >= imported.terrainCategories.size())
            {
                return "<unclassified>";
            }
            return imported.terrainCategories[value].name;
        };

        // The same landmarks the land/sea gate trusts, held to the coarser
        // claim terrain can make: the open ocean is ocean, and dry land is
        // not. WHERE is a choice; WHAT is there is not.
        Check(categoryAt((-150.0 + 180.0) / 360.0, 0.25) == "ocean",
            "the mid Pacific is not classified as ocean terrain");
        Check(categoryAt((-30.0 + 180.0) / 360.0, 0.50) == "ocean",
            "the mid Atlantic is not classified as ocean terrain");
        Check(categoryAt((100.0 + 180.0) / 360.0, 0.25) != "ocean",
            "inland Asia is classified as ocean terrain");
        Check(categoryAt((-100.0 + 180.0) / 360.0, 0.30) != "ocean",
            "North America is classified as ocean terrain");

        std::map<std::string, std::uint64_t> histogram;
        for (const std::uint8_t value : imported.terrainByPixel)
        {
            if (value != 0xFFu && value < imported.terrainCategories.size())
            {
                ++histogram[imported.terrainCategories[value].name];
            }
        }
        // Every category the file declares is actually used, and water is the
        // plurality -- the two facts a working classification of Earth has.
        std::string plurality;
        std::uint64_t most = 0;
        for (const adapter::TerrainCategory& category
            : imported.terrainCategories)
        {
            const std::uint64_t count = histogram[category.name];
            Check(count > 0,
                "terrain category '" + category.name
                    + "' is declared but never appears");
            if (count > most)
            {
                most = count;
                plurality = category.name;
            }
        }
        Check(plurality == "ocean",
            "the most common terrain is '" + plurality + "', not ocean");

        std::cout << "  terrain:";
        for (const auto& entry : histogram)
        {
            std::cout << ' ' << entry.first << '=' << entry.second;
        }
        std::cout << std::endl;
    }

    // --- inland water: rivers and lakes -------------------------------
    {
        Check(!imported.waterByPixel.empty(),
            "no per-pixel inland water, so neither rivers.bmp nor the terrain "
            "classification was available");
        Check(imported.waterByPixel.size()
                == static_cast<std::size_t>(imported.width) * imported.height,
            "the inland water raster is not width * height");
        Check(imported.riverWidthByPixel.size()
                == static_cast<std::size_t>(imported.width) * imported.height,
            "the river width raster is not width * height");
        Check(std::any_of(
                imported.riverWidthByPixel.begin(),
                imported.riverWidthByPixel.end(),
                [](std::uint8_t width) { return width != 0u; }),
            "the river width raster has no channel width values");
        Check(std::find(
                imported.riverWidthByPixel.begin(),
                imported.riverWidthByPixel.end(),
                static_cast<std::uint8_t>(77u))
                != imported.riverWidthByPixel.end(),
            "HOI3 river index 6 was not converted to 0.6 raster pixels");
        Check(std::find(
                imported.riverWidthByPixel.begin(),
                imported.riverWidthByPixel.end(),
                static_cast<std::uint8_t>(141u))
                != imported.riverWidthByPixel.end(),
            "HOI3 river index 11 was not converted to 1.1 raster pixels");
        // Rivers are thin and lakes are small: present, but a modest fraction
        // of the map. Loose bounds on purpose -- this catches "read nothing"
        // and "flagged everything", not a precise count.
        const std::uint64_t total = imported.waterByPixel.size();
        Check(imported.waterPixels > total / 5000
                && imported.waterPixels < total / 20,
            std::to_string(imported.waterPixels) + " of " + std::to_string(total)
                + " pixels are inland water, outside the plausible band");
        // A known lake -- the Caspian is inland water, not a sea zone this
        // classifier called land, so it must be flagged.
        const std::uint32_t cx = static_cast<std::uint32_t>(
            (51.0 + 180.0) / 360.0 * imported.width);
        const std::uint32_t cy = static_cast<std::uint32_t>(
            0.31 * imported.height);
        Check(imported.waterByPixel[
                static_cast<std::size_t>(cy) * imported.width + cx] != 0
            || imported.seaByIndex[imported.indexRaster[
                static_cast<std::size_t>(cy) * imported.width + cx]] != 0,
            "the Caspian is neither inland water nor a sea province");
        std::cout << "  inland water: " << imported.waterPixels << " pixels"
                  << std::endl;
    }

    if (failures != 0)
    {
        std::cerr << "province raster import: " << failures
                  << " failure(s)\n";
        return 3;
    }

    std::cout << "Province raster import: passed (" << imported.width << "x"
              << imported.height << ", " << imported.Count()
              << " provinces, " << imported.adjacency.size()
              << " derived adjacencies, average degree " << averageDegree
              << ", " << isolated << " isolated, "
              << imported.unassigned.size() << " disclaimed colours, "
              << imported.unknown.size() << " unknown, "
              << elapsed << " ms)\n";
    return 0;
}
