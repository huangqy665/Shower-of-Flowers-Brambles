#include "province_terrain_projection.hpp"

int main(int count, char** arguments)
{
    using namespace dillen::tools;
    try
    {
        if (count == 2 && std::string_view(arguments[1]) == "--self-test")
        {
            SelfTest();
            return 0;
        }
        Require(count == 3 && (std::string_view(arguments[1]) == "--emit" || std::string_view(arguments[1]) == "--check"),
            "usage: province_terrain_import --emit|--check <game-root> | --self-test");
        const std::filesystem::path root(arguments[2]);
        const auto rules = ParseRules(Read(root / "map/source/province_terrain_rules.txt"));
        const auto positions = ParsePositions(Read(root / "map/source/positions.txt"));
        const auto table = Read(root / "map/world/entities/world.dentitytable");
        dillen::adapter::ProvinceRasterImportOptions options;
        options.raster = root / "map/source/provinces.bmp";
        options.definitions = root / "map/source/definition.csv";
        options.terrain = root / "map/source/terrain.bmp";
        options.terrainDefinitions = root / "map/source/terrain.txt";
        options.northAtImageBottom = false;
        const auto raster = dillen::adapter::ImportProvinceRaster(options);
        const auto output = EmitTable(table, positions, raster, rules);
        if (std::string_view(arguments[1]) == "--emit")
        {
            std::cout << output;
            Require(static_cast<bool>(std::cout), "table output failed");
        }
        else Require(NormalizeLf(table) == output, "world.dentitytable terrain differs; apply --emit output before freezing");
        std::cerr << "province terrain: provinces=" << raster.Count() << " categories=" << raster.terrainCategories.size()
            << " geometry=" << raster.width << 'x' << raster.height << " point_samples=" << rules.pointSamples.size()
            << " unclassified_raster_pixels=" << raster.terrainUnclassifiedPixels << " unknown_province_colours=" << raster.unknown.size() << '\n';
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "province terrain import: " << error.what() << '\n';
        return 1;
    }
}
