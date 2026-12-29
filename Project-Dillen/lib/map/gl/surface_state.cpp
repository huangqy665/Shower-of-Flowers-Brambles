#include "surface_state.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace dillen::map_host {
namespace {

using Vector3 = std::array<float, 3>;
constexpr float tau = 2.f * std::numbers::pi_v<float>;

float dot(const Vector3& first, const Vector3& second)
{
    return first[0] * second[0] + first[1] * second[1] + first[2] * second[2];
}

Vector3 cross(const Vector3& first, const Vector3& second)
{
    return {
        first[1] * second[2] - first[2] * second[1],
        first[2] * second[0] - first[0] * second[2],
        first[0] * second[1] - first[1] * second[0]
    };
}

Vector3 camera_transform(const double* view, std::array<float, 12>& world_to_view)
{
    const auto row = [view](int offset) -> Vector3 {
        return {static_cast<float>(view[offset]), static_cast<float>(view[offset + 1]),
                static_cast<float>(view[offset + 2])};
    };
    const Vector3 right = row(0), up = row(4), back = row(8);
    const Vector3 offset{static_cast<float>(view[3]), static_cast<float>(view[7]), static_cast<float>(view[11])};
    const std::array<Vector3, 3> columns{cross(up, back), cross(back, right), cross(right, up)};
    const float determinant = dot(right, columns[0]);
    if (determinant == 0.f)
        throw std::invalid_argument("Singular map camera transform");
    const float inverse = 1.f / determinant;
    Vector3 eye{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const Vector3 basis{columns[0][axis] * inverse, columns[1][axis] * inverse, columns[2][axis] * inverse};
        eye[axis] = -dot(basis, offset);
        for (std::size_t component = 0; component < 3; ++component)
            world_to_view[component * 4 + axis] = basis[component];
    }
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const auto* basis = world_to_view.data() + axis * 4;
        world_to_view[axis * 4 + 3] = -dot({basis[0], basis[1], basis[2]}, eye);
    }
    return eye;
}

SurfaceMatrix legacy_view(float east, float height, float north)
{
    return {1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, -east, -north, height, 1};
}

SurfaceMatrix legacy_product(const SurfaceMatrix& first, const SurfaceMatrix& second)
{
    SurfaceMatrix result{};
    for (std::size_t row = 0; row < 4; ++row)
        for (std::size_t column = 0; column < 4; ++column)
            for (std::size_t inner = 0; inner < 4; ++inner)
                result[4 * row + column] += first[4 * row + inner] * second[4 * inner + column];
    return result;
}

}

int surface_style(std::string_view mode, std::string_view graphical_mode, int fallback)
{
    if (graphical_mode.empty())
        return fallback;
    return mode == graphical_mode ? 0 : 2;
}

SurfaceMatrix surface_translation(float east, float height, float north)
{
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, east, height, north, 1};
}

SurfaceView make_surface_view(const SurfaceSettings& settings, const dillen_map_camera_state& camera,
                              int viewport_width, int viewport_height, int style)
{
    if (settings.width <= 0 || settings.height <= 0 || viewport_width <= 0 || viewport_height <= 0 ||
        !(settings.fov_degrees > 0.f && settings.fov_degrees < 180.f) ||
        !(settings.near_plane > 0.f && settings.far_plane > settings.near_plane))
        throw std::invalid_argument("Invalid surface camera dimensions or frustum");

    const float width = static_cast<float>(settings.width);
    const float height = static_cast<float>(settings.height);
    const float screen_width = static_cast<float>(viewport_width);
    const float screen_height = static_cast<float>(viewport_height);
    const float look_at_u = static_cast<float>(camera.look_at_u);
    const float look_at_v = static_cast<float>(camera.look_at_v);
    const float bend = std::clamp(static_cast<float>(camera.bend), 0.f, 1.f);
    SurfaceView view{};
    view.dillen_map_parameters = {width, height, look_at_u, bend};
    std::copy_n(camera.gl_view_projection_column_major, 16, view.dillen_vp.begin());
    view.dillen_camera_eye = camera_transform(camera.view_row_major, view.world_to_view_);
    view.unit_ = tau / width;
    view.center_x_ = screen_width * 0.5f;
    view.center_y_ = screen_height * 0.5f;
    view.focal_ = view.center_y_ / std::tan(settings.fov_degrees * (std::numbers::pi_v<float> / 180.f) * 0.5f);
    view.near_ = settings.near_plane;
    view.far_ = settings.far_plane;
    view.polar_visible = camera.bend > 0.5 && camera.bend * settings.height < 0.5 * settings.width;

    const float distance = std::max(0.001f, static_cast<float>(camera.distance) * width / tau);
    const float tangent = std::tan(0.785f * 0.5f);
    view.zoom = screen_height / (distance * 2.f * tangent);
    view.height = screen_height / view.zoom / (2.f * tangent);
    const float east = look_at_u * width - 0.5f;
    const float north = height - 0.5f - look_at_v * height;
    view.fx_map_view = legacy_view(east, view.height, north);
    view.dillen_legacy_inverse = {1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, east, view.height, north, 1};

    constexpr float front = 8.f;
    const float rear = std::max(1200.f, view.height + 100.f);
    const float scale_y = 1.f / tangent;
    const float scale_x = scale_y / (screen_width / screen_height);
    view.dillen_legacy_projection_scale = {scale_x, scale_y};
    view.fx_map_projection = {
        scale_x, 0, 0, 0, 0, scale_y, 0, 0,
        0, 0, rear / (rear - front), 1, 0, 0, -front * rear / (rear - front), 0
    };
    view.sea_camera_position = {east, 0.f, north};
    view.sea_view_projection = legacy_product(legacy_view(0.f, view.height, 0.f), view.fx_map_projection);

    for (std::size_t index = 0; index < settings.terrain_sheet_heights.size(); ++index)
        if (view.height > settings.terrain_sheet_heights[index])
            view.level = static_cast<int>(index + 1);
    view.way = (style == 0 ? 0 : 2) + (view.level > 0 ? 1 : 0);
    view.trees_shown = style == 0 && view.height < 100.f;
    view.borders_shown = view.height < settings.border_cutoff;
    for (float threshold : settings.border_heights) {
        if (view.height < threshold)
            break;
        ++view.border_picture;
    }
    return view;
}

float SurfaceView::shift(float middle_x) const
{
    const float width = dillen_map_parameters[0];
    const float delta = middle_x - sea_camera_position[0];
    if (delta > width * 0.5f)
        return (delta - width) - delta;
    if (delta < -width * 0.5f)
        return (delta + width) - delta;
    return 0.f;
}

SurfaceMatrix SurfaceView::world_at(float middle_x, float middle_z) const
{
    return surface_translation(middle_x + shift(middle_x), 0.f, middle_z);
}

SurfaceMatrix SurfaceView::copy_world(float middle_x) const
{
    const float width = dillen_map_parameters[0];
    return surface_translation(std::round(shift(middle_x) / width) * width, 0.f, 0.f);
}

SurfaceMatrix SurfaceView::world_view_projection(float shift_pixels) const
{
    const auto projection = legacy_product(fx_map_view, fx_map_projection);
    if (shift_pixels == 0.f)
        return projection;
    return legacy_product(surface_translation(shift_pixels, 0.f, 0.f), projection);
}

SurfaceMatrix SurfaceView::water_border_wvp(float middle_x) const
{
    return world_view_projection(copy_world(middle_x)[12]);
}

SurfaceBounds SurfaceBounds::translated(float middle_x, float middle_z) const
{
    return {left + middle_x, bottom + middle_z, right + middle_x, top + middle_z};
}

bool SurfaceRect::intersects(SurfaceRect region) const
{
    return left < region.right && right > region.left && top < region.bottom && bottom > region.top;
}

bool SurfaceView::project(SurfaceBounds bounds, float shift_pixels, SurfaceRect& screen) const
{
    screen = {};
    if (bounds.left > bounds.right || bounds.bottom > bounds.top)
        return false;
    const auto [width, map_height, look_at_u, bend] = dillen_map_parameters;
    const float east = (bounds.left + bounds.right) * 0.5f + 0.5f + shift_pixels - look_at_u * width;
    const float north = (bounds.bottom + bounds.top) * 0.5f + 0.5f - map_height * 0.5f;
    const float half_width = (bounds.right - bounds.left) * 0.5f + 2.f;
    const float half_height = (bounds.top - bounds.bottom) * 0.5f + 2.f;
    if (std::abs(east) > width * 0.5f + half_width || std::abs(north) > map_height * 0.5f + half_height)
        return false;

    const float horizontal = east * unit_;
    const float vertical = north * unit_;
    const float padding = 4.f * unit_ + 0.00002f;
    Vector3 position{}, extent{};
    if (bend == 0.f) {
        position = {horizontal, vertical, 0.f};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const auto* basis = world_to_view_.data() + axis * 4;
            extent[axis] = std::abs(basis[0]) * (half_width * unit_) + std::abs(basis[1]) * (half_height * unit_)
                         + std::abs(basis[2]) * padding;
        }
    } else {
        const double longitude = bend * horizontal;
        const double latitude = bend * vertical;
        const double cosine = std::cos(latitude);
        const double outward = cosine * std::cos(longitude);
        const Vector3 normal{static_cast<float>(cosine * std::sin(longitude)),
                             static_cast<float>(std::sin(latitude)), static_cast<float>(outward)};
        position = {normal[0] / bend, normal[1] / bend, static_cast<float>((outward - 1.0) / bend)};
        const float arc = unit_ * std::sqrt(half_width * half_width + half_height * half_height);
        const float radius = arc + padding;
        const Vector3 eye{dillen_camera_eye[0] - position[0], dillen_camera_eye[1] - position[1],
                          dillen_camera_eye[2] - position[2]};
        const float spread = std::min(2.f, arc * bend + 0.00002f);
        if (dot(normal, eye) + spread * std::sqrt(dot(eye, eye)) + radius < 0.f)
            return false;
        extent.fill(radius);
    }

    Vector3 local{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const auto* basis = world_to_view_.data() + axis * 4;
        local[axis] = dot({basis[0], basis[1], basis[2]}, position) + basis[3];
    }
    float closest = -local[2] - extent[2];
    const float furthest = -local[2] + extent[2];
    if (furthest < near_ || closest > far_)
        return false;
    closest = std::max(closest, near_);
    float left = local[0] - extent[0], right = local[0] + extent[0];
    float top = -local[1] - extent[1], bottom = -local[1] + extent[1];
    left = center_x_ + focal_ * left / (left < 0.f ? closest : furthest) - 1.f;
    right = center_x_ + focal_ * right / (right > 0.f ? closest : furthest) + 1.f;
    top = center_y_ + focal_ * top / (top < 0.f ? closest : furthest) - 1.f;
    bottom = center_y_ + focal_ * bottom / (bottom > 0.f ? closest : furthest) + 1.f;
    if (right < 0.f || bottom < 0.f || left > 2.f * center_x_ || top > 2.f * center_y_)
        return false;
    screen = {left, top, right, bottom};
    return true;
}

SurfaceCopies SurfaceView::cull(SurfaceBounds absolute_bounds, float middle_x, bool sea) const
{
    SurfaceCopies result;
    const float nearest = sea ? 0.f : shift(middle_x);
    const std::size_t count = sea ? 1 : result.copy_shift.size();
    for (std::size_t index = 0; index < count; ++index) {
        const float offset = nearest + result.copy_shift[index] * dillen_map_parameters[0];
        if (project(absolute_bounds, offset, result.screen[index]))
            result.mask |= 1u << index;
    }
    return result;
}

bool SurfaceView::sees_tile(float left, float bottom, float size) const
{
    const SurfaceBounds area{left, bottom, left + size, bottom + size};
    SurfaceRect screen;
    const float width = dillen_map_parameters[0];
    return project(area, 0.f, screen) || project(area, -width, screen) || project(area, width, screen);
}

namespace {

constexpr std::uint16_t near_province = std::numeric_limits<std::uint16_t>::max();
constexpr std::size_t raster_texels = SurfaceLookups::raster_size * SurfaceLookups::raster_size;
constexpr std::size_t lookup_bytes = SurfaceLookups::lookup_size * SurfaceLookups::lookup_size * 4;

void validate_dimensions(int width, int height, std::size_t province_count)
{
    if (width <= 0 || height <= 0 || province_count < 2 || province_count > near_province)
        throw std::invalid_argument("Invalid surface raster dimensions or province count");
}

bool known(std::span<const std::uint8_t> visibility, std::size_t dense)
{
    return visibility.empty() || (dense < visibility.size() && visibility[dense] != 0);
}

std::uint8_t lift(std::uint8_t value)
{
    return value >= 230 ? 255 : static_cast<std::uint8_t>(value + 25);
}

}

void SurfaceLookups::prepare_samples(int width, int height, std::size_t province_count,
                                     std::vector<std::uint16_t> sea_samples, std::vector<std::uint16_t> fog_samples)
{
    validate_dimensions(width, height, province_count);
    if (sea_samples.size() != raster_texels || fog_samples.size() != raster_texels * 4)
        throw std::invalid_argument("Unexpected sea or fog sample count");
    width_ = width;
    height_ = height;
    province_count_ = province_count;
    selected_ = 0;
    sea_samples_ = std::move(sea_samples);
    fog_samples_ = std::move(fog_samples);
    base0_.assign(lookup_bytes, 0);
    base1_.assign(lookup_bytes, 0);
    lookup0 = base0_;
    lookup1 = base1_;
    sea0.assign(raster_texels * 4, 0);
    sea1.assign(raster_texels * 4, 0);
    fog.assign(raster_texels, 0);
    borders.assign(border_size * border_size * 4, 0);
    corners_.clear();
}

void SurfaceLookups::set_colours(std::span<const std::uint8_t> palette, std::span<const std::uint8_t> stripes,
                                 std::span<const std::uint8_t> visibility, int style, std::uint32_t selected_dense,
                                 bool update_sea, SurfacePattern pattern)
{
    if (!province_count_)
        throw std::logic_error("Surface lookup samples have not been prepared");
    if (stripes.empty())
        stripes = palette;
    const auto load = [&](std::vector<std::uint8_t>& target, std::span<const std::uint8_t> source) {
        if (source.size() > lookup_bytes || source.size() % 4 != 0)
            throw std::invalid_argument("Invalid province colour table");
        std::fill(target.begin(), target.end(), std::uint8_t{});
        const auto bytes = std::min(source.size(), province_count_ * 4);
        if (bytes > 4)
            std::memcpy(target.data() + 4, source.data() + 4, bytes - 4);
    };
    load(base0_, palette);
    load(base1_, stripes);
    if (pattern.paired) {
        for (std::size_t offset = 4; offset < province_count_ * 4; offset += 4)
            if (!base1_[offset + 3])
                std::memcpy(base1_.data() + offset, base0_.data() + offset, 4);
        if (pattern.swap)
            base0_.swap(base1_);
    }
    if (update_sea) {
        for (std::size_t index = 0; index < raster_texels; ++index) {
            const std::size_t dense = sea_samples_[index];
            if (dense && dense < province_count_) {
                std::memcpy(sea0.data() + 4 * index, base0_.data() + 4 * dense, 4);
                std::memcpy(sea1.data() + 4 * index, base1_.data() + 4 * dense, 4);
            } else {
                std::memset(sea0.data() + 4 * index, 0x80, 4);
                std::memset(sea1.data() + 4 * index, 0x80, 4);
            }
        }
    }

    if (pattern.obscured != 1.f && !visibility.empty()) {
        for (std::size_t dense = 1; dense < province_count_; ++dense) {
            if (known(visibility, dense)) continue;
            const auto offset = dense * 4;
            for (std::size_t channel = offset; channel < offset + 3; ++channel) {
                base0_[channel] = static_cast<std::uint8_t>(base0_[channel] * pattern.obscured);
                base1_[channel] = static_cast<std::uint8_t>(base1_[channel] * pattern.obscured);
            }
        }
    }
    style_ = style;
    if (style_ == 0) {
        for (std::size_t dense = 1; dense < province_count_; ++dense) {
            const bool visible = known(visibility, dense);
            const auto offset = dense * 4;
            base0_[offset] = visible ? 255 : 128;
            base0_[offset + 1] = base1_[offset + 1] = 0;
            base0_[offset + 2] = 0;
            base0_[offset + 3] = base1_[offset + 3] = 255;
        }
    }
    lookup0 = base0_;
    lookup1 = base1_;
    selected_ = 0;
    select_dense(selected_dense);
}

void SurfaceLookups::set_fog(std::span<const std::uint8_t> visibility)
{
    if (!province_count_)
        throw std::logic_error("Surface lookup samples have not been prepared");
    std::vector<float> worth(near_province + 1, 0.f);
    worth[near_province] = 1.f;
    for (std::size_t dense = 1; dense < province_count_; ++dense)
        worth[dense] = known(visibility, dense) ? 1.f : 0.6f;

    const auto fraction = [](int coordinate, int length) {
        const float position = static_cast<float>(coordinate) * static_cast<float>(length) / raster_size;
        return position - std::floor(position);
    };
    std::array<float, raster_size> horizontal{};
    for (int column = 0; column < raster_size; ++column)
        horizontal[column] = fraction(column, width_);
    for (int row = 0; row < raster_size; ++row) {
        const float vertical = fraction(row, height_);
        for (int column = 0; column < raster_size; ++column) {
            const std::size_t index = row * raster_size + column;
            const auto* samples = fog_samples_.data() + index * 4;
            const float east = horizontal[column];
            const float south = worth[samples[0]] * (1.f - east) + worth[samples[1]] * east;
            const float north = worth[samples[2]] * (1.f - east) + worth[samples[3]] * east;
            const float value = south * (1.f - vertical) + north * vertical;
            fog[index] = static_cast<std::uint8_t>(255.f * value);
        }
    }
}

void SurfaceLookups::write_lookup(std::uint32_t dense, bool selected)
{
    if (!dense || dense >= province_count_)
        return;
    const std::size_t offset = dense * 4;
    if (style_ == 0) {
        lookup0[offset + 1] = lookup1[offset + 1] = selected ? 25 : 0;
        return;
    }
    for (std::size_t channel = offset; channel < offset + 3; ++channel) {
        lookup0[channel] = selected ? lift(base0_[channel]) : base0_[channel];
        lookup1[channel] = selected ? lift(base1_[channel]) : base1_[channel];
    }
    lookup0[offset + 3] = selected ? 255 : base0_[offset + 3];
    lookup1[offset + 3] = selected ? 255 : base1_[offset + 3];
}

void SurfaceLookups::select_dense(std::uint32_t selected_dense)
{
    if (selected_ == selected_dense)
        return;
    write_lookup(selected_, false);
    write_lookup(selected_dense, true);
    selected_ = selected_dense;
}

void BorderTopology::validate() const
{
    if (initial.empty() || initial.front().country || initial.front().diagonal ||
        initial.front().province || provinces.empty())
        throw std::invalid_argument("Invalid border lookup sentinel");
    const auto badCorner = [&](std::uint32_t index) { return index >= initial.size(); };
    const auto badCell = [&](auto dense) { return static_cast<std::size_t>(dense) >= provinces.size(); };
    std::uint32_t previous = 0;
    for (const auto& junction : junctions) {
        if (junction.corner <= previous || badCorner(junction.corner) ||
            std::ranges::any_of(junction.neighbours, badCorner) ||
            std::ranges::any_of(junction.sides, badCell) ||
            badCell(junction.centre) || junction.recolour > 1)
            throw std::invalid_argument("Invalid border junction");
        previous = junction.corner;
    }
    for (const auto& province : provinces)
        if (std::ranges::any_of(province.corners, badCorner) ||
            std::ranges::any_of(province.edges, badCell))
            throw std::invalid_argument("Invalid province border index");
}

namespace {

void refresh_corners(std::span<BorderCorner> corners,
                     std::span<const BorderJunction> junctions,
                     std::span<const std::uint16_t> groups)
{
    enum Side : unsigned { East, West, North, South };
    for (const auto& junction : junctions) {
        if (!junction.recolour) continue;
        auto& bits = corners[junction.corner].country;
        bits = 0;
        if (!junction.centre) continue;
        const auto group = groups[junction.centre];
        for (std::size_t side = 0; side < junction.sides.size(); ++side)
            if (junction.sides[side] && groups[junction.sides[side]] != group)
                bits |= static_cast<std::uint8_t>(1u << side);
    }

    for (const auto& junction : junctions) {
        auto& corner = corners[junction.corner];
        if (!corner.country) {
            corner.diagonal &= 0xf7;
            continue;
        }
        if (!corner.diagonal || !(junction.cut & 15)) continue;
        const auto cut = [&](unsigned flag, Side vertical, Side horizontal) {
            if (!(junction.cut & flag) || !(corner.country & ((1u << vertical) | (1u << horizontal))))
                return;
            corner.diagonal |= 8;
            for (const auto side : {vertical, horizontal}) {
                const auto& adjacent = corners[junction.neighbours[side]];
                if (!(adjacent.country & (1u << (side ^ 1u))))
                    corner.country &= static_cast<std::uint8_t>(~(1u << side));
            }
        };
        cut(1, North, East);
        cut(2, South, West);
        cut(8, South, East);
        cut(4, North, West);
    }

    for (const auto& junction : junctions) {
        auto& corner = corners[junction.corner];
        const auto& [east, west, north, south] = junction.neighbours;
        const auto diagonal = [&](bool active) {
            if (active) corner.diagonal |= 8;
            else corner.diagonal &= 0xf7;
        };
        switch (corner.diagonal & 7) {
        case 1:
        case 2:
            for (const auto side : {West, East, North, South}) {
                const auto adjacent = junction.neighbours[side];
                if (adjacent && (corner.country & (1u << side)))
                    corners[adjacent].country |= static_cast<std::uint8_t>(1u << (side ^ 1u));
            }
            break;
        case 3: diagonal(corners[west].diagonal == 9 || corners[north].diagonal == 9); break;
        case 4: diagonal(corners[west].diagonal == 10 || corners[south].diagonal == 10); break;
        case 5: diagonal(corners[east].diagonal == 9 || corners[south].diagonal == 9); break;
        case 6: diagonal(corners[east].diagonal == 10 || corners[north].diagonal == 10); break;
        }
    }
}

}

void SurfaceLookups::set_borders(const BorderTopology& topology,
                                 std::span<const std::uint16_t> groups, bool reset)
{
    const auto& provinces = topology.provinces;
    if (!groups.empty() && groups.size() != provinces.size())
        throw std::invalid_argument("Boundary groups do not match the surface");
    if (reset || groups.empty() || corners_.size() != topology.initial.size())
        corners_ = topology.initial;
    if (!groups.empty())
        refresh_corners(corners_, topology.junctions, groups);
    constexpr std::size_t texels = border_size * border_size;
    constexpr std::size_t stride = 14;
    const std::size_t last = std::min(provinces.size(), texels / stride);
    borders.assign(texels * 4, 0);
    std::size_t written = 0;
    for (std::size_t dense = 1; dense < last; ++dense) {
        const std::size_t start = stride * dense;
        if (written < start)
            std::memset(borders.data() + written * 4, 0, (start - written) * 4);
        written = start;
        const auto& province = provinces[dense];
        for (const auto edge : province.edges) {
            if (written == texels)
                break;
            const auto neighbour = static_cast<std::size_t>(edge);
            const bool same = groups.empty() || groups[dense] == groups[neighbour];
            auto* target = borders.data() + 4 * written++;
            target[0] = target[1] = 0;
            target[2] = 255;
            target[3] = same ? 0 : 0x40;
        }
        for (const auto index : province.corners) {
            if (written == texels)
                break;
            const auto& corner = corners_[index];
            auto* target = borders.data() + 4 * written++;
            target[0] = static_cast<std::uint8_t>(corner.country * 8);
            target[1] = static_cast<std::uint8_t>(corner.diagonal * 8);
            target[2] = 0;
            target[3] = static_cast<std::uint8_t>(corner.province * 8);
        }
    }
}

}
