#include "surface_overlays.hpp"

#include "surface_device.hpp"
#include "surface_state.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

namespace dillen::map_host {
namespace {

struct Point {
    float horizontal;
    float vertical;

    Point operator+(Point other) const { return {horizontal + other.horizontal, vertical + other.vertical}; }
    Point operator-(Point other) const { return {horizontal - other.horizontal, vertical - other.vertical}; }
    Point operator*(float factor) const { return {horizontal * factor, vertical * factor}; }
    Point operator/(float divisor) const { return {horizontal / divisor, vertical / divisor}; }
    bool Finite() const { return std::isfinite(horizontal) && std::isfinite(vertical); }
    float Length() const { return std::sqrt(horizontal * horizontal + vertical * vertical); }

    Point Unit(Point fallback) const
    {
        const float length = Length();
        return length > 1e-6f ? *this / length : fallback;
    }
};

struct Mesh {
    std::vector<MapVertex> vertices;
    std::vector<std::uint32_t> indices;

    void Clear()
    {
        vertices.clear();
        indices.clear();
    }

    void FinishQuad()
    {
        const auto first = static_cast<std::uint32_t>(vertices.size() - 4);
        indices.insert(indices.end(), {first, first + 1, first + 2, first + 1, first + 3, first + 2});
    }
};

struct LinkMesh : Mesh {
    float west{}, east{};
    float mapWidth{};
    std::array<int, 2> viewport{};
};

void BuildHierarchy(LinkMesh& mesh, std::span<const float> links, float mapWidth, std::array<int, 2> viewport)
{
    mesh.Clear();
    mesh.mapWidth = mapWidth;
    mesh.viewport = viewport;
    mesh.west = std::numeric_limits<float>::infinity();
    mesh.east = -mesh.west;
    constexpr float stepsPerTurn = 512.f;
    while (links.size() >= 6) {
        Point start{links[0], links[1]};
        Point end{links[2], links[3]};
        const float width = links[4];
        const float tint = links[5];
        links = links.subspan(6);
        const Point along = end - start;
        const float length = along.Length();
        if (!(length > 0.f && width > 0.f && tint >= 0.f && tint <= 16777215.f)
            || !std::isfinite(length) || !std::isfinite(width)) continue;
        const auto rgb = static_cast<std::uint32_t>(tint);
        const float turn = std::floor((start.horizontal + end.horizontal) * 0.5f / mapWidth) * mapWidth;
        start.horizontal -= turn;
        end.horizontal -= turn;
        const Point across = Point{along.vertical, -along.horizontal} * (width / length);
        const float pictures = length / (2.f * width) * 0.2f;
        const int steps = static_cast<int>(std::clamp(std::ceil(length / mapWidth * stepsPerTurn), 1.f, stepsPerTurn));
        mesh.west = std::min(mesh.west, std::min(start.horizontal, end.horizontal) - std::abs(across.horizontal));
        mesh.east = std::max(mesh.east, std::max(start.horizontal, end.horizontal) + std::abs(across.horizontal));
        const auto corner = [&](Point centre, float side, float repeat) {
            const Point offset = across * (2.f * side - 1.f);
            const Point point = centre + offset;
            auto& vertex = mesh.vertices.emplace_back();
            vertex.position = {point.horizontal - 0.5f, point.vertical - 0.5f, 0.f};
            vertex.custom0 = {side, repeat, 1.f, 1.f};
            vertex.custom1 = {offset.horizontal, offset.vertical, viewport[0] * 0.5f, viewport[1] * 0.5f};
            vertex.color = {((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, 1.f};
        };
        for (int step = 0; step <= steps; ++step) {
            const float fraction = static_cast<float>(step) / static_cast<float>(steps);
            const Point centre = step == steps ? end : start + along * fraction;
            corner(centre, 0.f, pictures * fraction);
            corner(centre, 1.f, pictures * fraction);
            if (step != 0) mesh.FinishQuad();
        }
    }
}

struct Strip {
    std::vector<float> points;
    Mesh mesh;
    float west{}, east{};
    float progress{};
    std::size_t picture{};
};

Point Cubic(Point before, Point start, Point end, Point after, float weight)
{
    return (start * 2.f + (end - before) * weight
        + (before * 2.f - start * 5.f + end * 4.f - after) * (weight * weight)
        + (start * 3.f - before - end * 3.f + after) * (weight * weight * weight)) * 0.5f;
}

bool BuildStrip(Strip& strip, std::span<const float> points)
{
    constexpr std::size_t cuts = 20;
    constexpr std::size_t headCuts = 120;
    constexpr float lead = 5.f;
    constexpr float halfWidth = 2.f;
    constexpr float headLength = 4.f;
    constexpr float shaftColumn = 0.5f;
    constexpr Point right{1.f, 0.f};
    constexpr Point up{0.f, -1.f};
    const auto point = [&](std::size_t offset) { return Point{points[offset], points[offset + 1]}; };
    const Point first = point(0);
    const Point last = point(points.size() - 2);
    std::vector<Point> control;
    control.reserve(points.size() / 2 + 2);
    control.push_back(first - (point(2) - first).Unit(right) * lead);
    for (std::size_t offset = 0; offset < points.size(); offset += 2) {
        if (offset + 3 < points.size() && std::abs(points[offset + 2] - points[offset]) < 0.1f
            && std::abs(points[offset + 3] - points[offset + 1]) < 0.1f) {
            offset += 2;
            continue;
        }
        control.push_back(point(offset));
    }
    control.push_back(last + (last - point(points.size() - 4)).Unit(right) * lead);
    if (control.size() < 4) return false;

    const std::size_t count = (control.size() - 3) * cuts;
    strip.points.assign(points.begin(), points.end());
    strip.west = std::numeric_limits<float>::infinity();
    strip.east = -strip.west;
    auto& mesh = strip.mesh;
    mesh.Clear();
    mesh.vertices.reserve(count * 2);
    mesh.indices.reserve((count - 1) * 6);
    Point priorNormal{};
    for (std::size_t leg = 1; leg + 2 < control.size(); ++leg) {
        const auto curve = [&](float fraction) {
            return Cubic(control[leg - 1], control[leg], control[leg + 1], control[leg + 2], fraction);
        };
        for (std::size_t cut = 0; cut < cuts; ++cut) {
            const float fraction = static_cast<float>(cut) / cuts;
            const Point centre = curve(fraction);
            const Point tangent = curve(fraction + 1.f / cuts) - centre;
            const Point normal = Point{tangent.vertical, -tangent.horizontal}.Unit(up);
            const Point across = leg == 1 ? normal : ((priorNormal + normal) * 0.5f).Unit(normal);
            priorNormal = normal;
            const std::size_t index = (leg - 1) * cuts + cut;
            float column = shaftColumn;
            if (index + headCuts > count) {
                const float distance = (centre - control[control.size() - 2]).Length();
                column += (1.f - shaftColumn) * std::clamp(1.f - distance / headLength, 0.f, 1.f);
            }
            const auto edge = [&](Point position, float row) {
                strip.west = std::min(strip.west, position.horizontal);
                strip.east = std::max(strip.east, position.horizontal);
                auto& vertex = mesh.vertices.emplace_back();
                vertex.position = {position.horizontal - 0.5f, 0.f, position.vertical - 0.5f};
                vertex.custom0 = {vertex.position[0], 0.f, vertex.position[2], 1.f};
                vertex.uv = {static_cast<float>(index) / static_cast<float>(count), 0.f};
                vertex.uv2 = {column, row};
            };
            edge(centre + across * halfWidth, 0.f);
            edge(centre - across * halfWidth, 0.5f);
            if (index != 0) mesh.FinishQuad();
        }
    }
    return true;
}

struct Pointer {
    Point start, next, size;
};

struct Projection {
    struct Position {
        float east, north, depth;
    };

    double width, equator, unit, bend, longitude;
    Point centre;
    float focal;
    float pixelsPerUnit;
    std::array<float, 3> eye;
    std::array<float, 12> view;

    Projection(const dillen_map_camera_state& camera, const SurfaceView& surface, int viewportWidth, int viewportHeight)
        : width(surface.dillen_map_parameters[0]), equator(surface.dillen_map_parameters[1] * 0.5),
          unit(2.0 * std::numbers::pi / width),
          bend(std::clamp(camera.bend, 0.0, 1.0)), longitude(camera.look_at_u * width),
          centre{static_cast<float>(viewportWidth) * 0.5f, static_cast<float>(viewportHeight) * 0.5f},
          focal(centre.vertical / std::tan(std::numbers::pi_v<float> / 8.f)),
          pixelsPerUnit(camera.distance > 0.0 ? static_cast<float>(focal * unit / camera.distance) : 0.f),
          eye(surface.dillen_camera_eye)
    {
        for (std::size_t index = 0; index < view.size(); ++index)
            view[index] = static_cast<float>(camera.view_row_major[index]);
    }

    Position Surface(double east, double north, Position& normal) const
    {
        const double horizontal = east * unit;
        const double vertical = north * unit;
        if (bend == 0.0) {
            normal = {0.f, 0.f, 1.f};
            return {static_cast<float>(horizontal), static_cast<float>(vertical), 0.f};
        }
        const double cosine = std::cos(bend * vertical);
        const double depth = cosine * std::cos(bend * horizontal);
        normal = {static_cast<float>(cosine * std::sin(bend * horizontal)),
                  static_cast<float>(std::sin(bend * vertical)), static_cast<float>(depth)};
        return {static_cast<float>(normal.east / bend), static_cast<float>(normal.north / bend),
                static_cast<float>((depth - 1.0) / bend)};
    }

    Position Transform(Position world) const
    {
        const auto row = [&](int offset) {
            return view[offset] * world.east + view[offset + 1] * world.north
                + view[offset + 2] * world.depth + view[offset + 3];
        };
        return {row(0), row(4), row(8)};
    }

    bool Place(const Pointer& pointer, Point& anchor, Point& direction) const
    {
        double east = pointer.start.horizontal - longitude;
        east -= std::floor(east / width + 0.5) * width;
        const double north = pointer.start.vertical - equator;
        Position normal;
        const Position world = Surface(east, north, normal);
        if (normal.east * (eye[0] - world.east) + normal.north * (eye[1] - world.north)
            + normal.depth * (eye[2] - world.depth) <= 0.f) return false;
        const Position origin = Transform(world);
        const float depth = -origin.depth;
        if (depth < 0.01f || depth > 100.f) return false;
        const Point offset = Point{origin.east, -origin.north} * (focal / depth);
        if (std::abs(offset.horizontal) > centre.horizontal + pointer.size.horizontal * 0.5f
            || std::abs(offset.vertical) > centre.vertical + pointer.size.vertical * 0.5f) return false;
        const Point leg = pointer.next - pointer.start;
        const Position next = Transform(Surface(east + leg.horizontal, north + leg.vertical, normal));
        const Point heading{next.east * depth + origin.east * next.depth,
                            -next.north * depth - origin.north * next.depth};
        const float length = heading.Length();
        if (!(length > 0.f) || !heading.Finite()) return false;
        direction = heading / length;
        anchor = {std::nearbyint(centre.horizontal + offset.horizontal),
                  std::nearbyint(centre.vertical + offset.vertical)};
        return true;
    }
};

void BuildPointers(Mesh& mesh, std::span<const Pointer> pointers, const Projection& projection,
                   float scale, float offset, int frames)
{
    mesh.Clear();
    const float half = scale * projection.pixelsPerUnit;
    const float radius = offset * projection.pixelsPerUnit;
    if (!(half > 0.f) || !std::isfinite(half) || !std::isfinite(radius)) return;
    const float frameWidth = 1.f / static_cast<float>(frames);
    for (const auto& pointer : pointers) {
        Point anchor, direction;
        if (!projection.Place(pointer, anchor, direction)) continue;
        const float edge = 0.5f / std::max(std::abs(direction.horizontal) / pointer.size.horizontal,
                                           std::abs(direction.vertical) / pointer.size.vertical);
        const Point centre = anchor + direction * std::max(radius, edge + half);
        const Point across = direction * half;
        const Point down{-across.vertical, across.horizontal};
        const auto corner = [&](Point point, float column, float row) {
            auto& vertex = mesh.vertices.emplace_back();
            vertex.position = {point.horizontal, point.vertical, 0.f};
            vertex.uv = {column, row};
            vertex.color = {1.f, 1.f, 1.f, 1.f};
        };
        corner(centre - across - down, 0.f, 0.f);
        corner(centre + across - down, frameWidth, 0.f);
        corner(centre - across + down, 0.f, 1.f);
        corner(centre + across + down, frameWidth, 1.f);
        mesh.FinishQuad();
    }
}

bool Available(const Device& device, const std::string& path)
{
    if (path.empty()) return false;
    const auto [width, height] = device.Dimensions(path);
    return width > 0 && height > 0;
}

}

struct Overlays::State {
    std::string hierarchyEffect, hierarchyTechnique, hierarchyPicture;
    std::string pointerEffect, pointerTechnique, pointerPicture;
    int frames;
    float scale, offset;
    std::string bandEffect, bandTechnique;
    std::array<std::string, 4> pictures;
    std::vector<float> lastLinks, lastPaths;
    std::vector<Pointer> pointers;
    std::vector<Strip> strips;
    LinkMesh hierarchy;
    Mesh billboards;
    float phase = 0.f;

    explicit State(Reader& reader)
        : hierarchyEffect(reader.String()), hierarchyTechnique(reader.String()), hierarchyPicture(reader.String()),
          pointerEffect(reader.String()), pointerTechnique(reader.String()), pointerPicture(reader.String()),
          frames(reader.Int()), scale(reader.Float()), offset(reader.Float()),
          bandEffect(reader.String()), bandTechnique(reader.String())
    {
        if (reader.Int() != static_cast<int>(pictures.size()))
            throw std::runtime_error("Invalid map path picture count");
        for (auto& picture : pictures) picture = reader.String();
    }

    void ReadPaths(const Device& device, std::span<const float> input)
    {
        constexpr std::size_t header = 6;
        pointers.clear();
        const bool showPointers = scale > 0.f && frames > 0 && !pointerEffect.empty() && Available(device, pointerPicture);
        std::size_t used = 0;
        while (input.size() >= header) {
            const float count = input[0];
            if (!std::isfinite(count) || count < 2.f || count != std::trunc(count)
                || count > static_cast<double>((input.size() - header) / 2)) break;
            const bool selected = input[1] == 1.f;
            const float progress = input[2];
            const float type = input[3];
            const Point size{input[4], input[5]};
            const auto points = input.subspan(header, static_cast<std::size_t>(count) * 2);
            input = input.subspan(header + points.size());
            const Point start{points[0], points[1]}, next{points[2], points[3]};
            if (!start.Finite() || !next.Finite()) continue;
            if (showPointers && (start.horizontal != next.horizontal || start.vertical != next.vertical)
                && size.Finite() && size.horizontal > 0.f && size.vertical > 0.f)
                pointers.push_back({start, next, size});

            if (!selected || !std::isfinite(progress) || bandEffect.empty()) continue;
            std::size_t picture = type >= 0.f && type < static_cast<float>(pictures.size())
                ? static_cast<std::size_t>(type) : 0;
            if (!Available(device, pictures[picture])) {
                if (picture == 0 || !Available(device, pictures[0])) continue;
                picture = 0;
            }
            if (used == strips.size() || !std::ranges::equal(points, strips[used].points)) {
                if (!std::ranges::all_of(points, [](float value) { return std::isfinite(value); })) continue;
                if (used == strips.size()) strips.emplace_back();
                if (!BuildStrip(strips[used], points)) continue;
            }
            auto& strip = strips[used++];
            strip.picture = picture;
            strip.progress = std::clamp(progress, 0.f, 1.f);
        }
        strips.resize(used);
    }

    void DrawHierarchy(Device& device, const SurfaceView& view) const
    {
        if (hierarchy.indices.empty() || hierarchyEffect.empty() || !Available(device, hierarchyPicture)) return;
        device.Use(hierarchyEffect, hierarchyTechnique);
        device.Set("Time", phase);
        device.Set("CameraPosition", std::array{0.f, 0.f});
        device.Set("WorldViewProjectionMatrix", view.world_view_projection());
        device.Texture("LineTexture", hierarchyPicture);
        const float centre = view.dillen_map_parameters[2];
        const float west = hierarchy.west / hierarchy.mapWidth;
        const float east = hierarchy.east / hierarchy.mapWidth;
        for (float shift : SurfaceCopies::copy_shift) {
            if (east + shift < centre - 0.5f || west + shift > centre + 0.5f) continue;
            device.Set("dillen_copy_shift", shift);
            device.Dynamic(hierarchy.vertices, hierarchy.indices);
        }
    }

    void DrawStrips(Device& device, const SurfaceView& view, double centre, float width) const
    {
        if (strips.empty()) return;
        device.Use(bandEffect, bandTechnique);
        device.Set("WorldViewProjectionMatrix", view.world_view_projection());
        for (const auto& strip : strips) {
            const double middle = (strip.west + strip.east) * 0.5;
            const double nearest = std::nearbyint((centre - middle) / width);
            device.Set("CurrentProgress", strip.progress);
            device.Texture("tex0", pictures[strip.picture]);
            for (int copy = -1; copy <= 1; ++copy) {
                const float shift = static_cast<float>(nearest + copy);
                const double distance = shift * width - centre;
                if (strip.east + distance < -width * 0.5 || strip.west + distance > width * 0.5) continue;
                device.Set("dillen_copy_shift", shift);
                device.Dynamic(strip.mesh.vertices, strip.mesh.indices);
            }
        }
    }

    void DrawPointers(Device& device, const Projection& projection)
    {
        BuildPointers(billboards, pointers, projection, scale, offset, frames);
        if (billboards.indices.empty()) return;
        const SurfaceMatrix canvas{
            1.f / projection.centre.horizontal, 0.f, 0.f, 0.f,
            0.f, -1.f / projection.centre.vertical, 0.f, 0.f,
            0.f, 0.f, 1.f, 0.f,
            -1.f, 1.f, 0.f, 1.f};
        device.Use(pointerEffect, pointerTechnique);
        device.Set("fx_canvas_transform", canvas);
        device.Set("vMultiplier", 1.f);
        device.Set("vScale", 1.f);
        device.Set("vFlip", 1.f);
        device.Set("vXOffset", 0.f);
        device.Texture("tex0", pointerPicture);
        device.Dynamic(billboards.vertices, billboards.indices);
    }
};

Overlays::Overlays(Reader& reader) : state_(std::make_unique<State>(reader)) {}
Overlays::~Overlays() = default;

void Overlays::Draw(Device& device, const SurfaceView& view, const dillen_map_camera_state& camera,
    int mapWidth, int mapHeight, int viewportWidth, int viewportHeight,
    std::span<const float> links, std::span<const float> paths, float deltaSeconds)
{
    if (mapWidth <= 0 || mapHeight <= 0 || viewportWidth <= 0 || viewportHeight <= 0) return;
    auto& state = *state_;
    if (!links.empty()) {
        state.phase = std::fmod(state.phase + deltaSeconds * 12.f, 100.f);
        const std::array viewport{viewportWidth, viewportHeight};
        if (state.hierarchy.mapWidth != static_cast<float>(mapWidth) || state.hierarchy.viewport != viewport
            || !std::ranges::equal(links, state.lastLinks)) {
            BuildHierarchy(state.hierarchy, links, static_cast<float>(mapWidth), viewport);
            state.lastLinks.assign(links.begin(), links.end());
        }
        state.DrawHierarchy(device, view);
    }
    if (!std::ranges::equal(paths, state.lastPaths)) {
        state.ReadPaths(device, paths);
        state.lastPaths.assign(paths.begin(), paths.end());
    }
    state.DrawStrips(device, view, camera.look_at_u * mapWidth, static_cast<float>(mapWidth));
    if (!state.pointers.empty())
        state.DrawPointers(device, Projection(camera, view, viewportWidth, viewportHeight));
}

}
