#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>

#include "province_raster_import.hpp"
#include "syntax_parser.hpp"

namespace {

using dillen::syntax::Node;
using dillen::syntax::NodeKind;

std::string Read(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot read " + path.generic_string());
    return {(std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>()};
}

const Node* Find(const Node& node, std::string_view key)
{
    const Node* result = nullptr;
    for (const auto& entry : node.entries)
    {
        if (!entry.key || entry.key->text != key) continue;
        if (result) throw std::runtime_error("duplicate key " + std::string(key));
        result = entry.value.get();
    }
    return result;
}

double Number(std::string_view text)
{
    double number = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), number);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || !std::isfinite(number))
        throw std::runtime_error("invalid number " + std::string(text));
    return number;
}

std::uint32_t Identifier(std::string_view text)
{
    std::uint32_t identifier = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), identifier);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || identifier == 0)
        throw std::runtime_error("invalid identifier " + std::string(text));
    return identifier;
}

std::string Normalize(std::string bytes)
{
    std::string normalized;
    for (const auto character : bytes) if (character != '\r') normalized += character;
    return normalized;
}

}

int main(int count, char** arguments)
{
    try
    {
        if (count != 3 || (std::string_view(arguments[1]) != "--check" && std::string_view(arguments[1]) != "--emit"))
            throw std::runtime_error("usage: port_link_import --check|--emit <game-root>");
        const std::filesystem::path root(arguments[2]);
        const auto geographyBytes = Read(root / "map/world/entities/world.dentitytable");
        const auto positionsBytes = Read(root / "map/source/positions.txt");
        const auto geography = dillen::syntax::ParseStructuredText(geographyBytes);
        const auto positions = dillen::syntax::ParseStructuredText(positionsBytes);
        if (!geography.Succeeded() || !positions.Succeeded()) throw std::runtime_error("source syntax is invalid");
        const auto* table = Find(geography.document.root, "entity_table");
        const auto* rows = table ? Find(*table, "rows") : nullptr;
        if (!rows) throw std::runtime_error("missing authoritative geography rows");
        std::map<std::uint32_t, bool> sea;
        for (const auto& entry : rows->entries)
        {
            if (!entry.key || entry.key->text != "row" || entry.value->entries.size() < 3)
                throw std::runtime_error("invalid authoritative geography row");
            const auto& columns = entry.value->entries;
            const auto identifier = Identifier(columns[1].value->scalar.text);
            if (!sea.emplace(identifier, Number(columns[2].value->scalar.text) != 0).second)
                throw std::runtime_error("duplicate geography identifier");
        }
        dillen::adapter::ProvinceRasterImportOptions options;
        options.raster = root / "map/source/provinces.bmp";
        options.definitions = root / "map/source/definition.csv";
        options.northAtImageBottom = false;
        const auto raster = dillen::adapter::ImportProvinceRaster(options);
        if (!raster) throw std::runtime_error(raster.message);
        std::set<std::uint32_t> connectedSeas;
        for (const auto& edge : raster.adjacency)
        {
            const auto first = raster.sourceIdByIndex.at(edge.first);
            const auto second = raster.sourceIdByIndex.at(edge.second);
            if (sea.at(first) && sea.at(second))
            {
                connectedSeas.insert(first);
                connectedSeas.insert(second);
            }
        }
        std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> links;
        std::set<std::uint32_t> seen;
        std::size_t rejected = 0;
        for (const auto& entry : positions.document.root.entries)
        {
            if (!entry.key) throw std::runtime_error("unkeyed position entry");
            const auto source = Identifier(entry.key->text);
            if (!seen.insert(source).second) throw std::runtime_error("duplicate position entry");
            const auto* buildings = Find(*entry.value, "building_position");
            const auto* port = buildings ? Find(*buildings, "naval_base") : nullptr;
            if (!port) continue;
            const auto* horizontal = Find(*port, "x");
            const auto* vertical = Find(*port, "y");
            if (!horizontal || !vertical || horizontal->kind != NodeKind::Scalar || vertical->kind != NodeKind::Scalar)
                throw std::runtime_error("incomplete position for " + std::to_string(source));
            const auto positionX = Number(horizontal->scalar.text);
            const auto positionY = Number(vertical->scalar.text);
            if (positionX < 0 || positionX >= raster.width || positionY < 0 || positionY >= raster.height)
                throw std::runtime_error("out-of-bounds position for " + std::to_string(source));
            const auto column = static_cast<std::uint32_t>(positionX);
            const auto row = raster.height - 1 - static_cast<std::uint32_t>(positionY);
            const auto index = raster.indexRaster.at(static_cast<std::size_t>(row) * raster.width + column);
            const auto target = raster.sourceIdByIndex.at(index);
            if (sea.at(source) || target == 0 || !sea.at(target) || connectedSeas.count(target) == 0)
            {
                ++rejected;
                continue;
            }
            links.emplace(source, std::make_pair(target, entry.span.begin.line));
        }
        std::ostringstream output;
        output << "Province;Sea;PositionLine;Source\n";
        for (const auto& [source, destination] : links)
            output << source << ';' << destination.first << ';' << destination.second << ";map/source/positions.txt\n";
        if (std::string_view(arguments[1]) == "--emit") std::cout << output.str();
        else if (Normalize(Read(root / "map/source/port_links.csv")) != output.str())
            throw std::runtime_error("port_links.csv differs from authoritative source geometry; regenerate before freezing");
        std::cerr << "port links=" << links.size() << " rejected points=" << rejected << " geometry=" << raster.width << 'x' << raster.height << '\n';
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "port import: " << error.what() << '\n';
        return 1;
    }
}
