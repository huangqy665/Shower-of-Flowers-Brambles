#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "dillen_map_bridge.h"

namespace dillen::map_host {

using SurfaceMatrix = std::array<float, 16>;

struct SurfaceSettings {
    int width = 0;
    int height = 0;
    std::vector<float> terrain_sheet_heights{500.f};
    std::vector<float> border_heights{150.f, 500.f};
    float border_cutoff = 500.f;
    float fov_degrees = 45.f;
    float near_plane = 0.01f;
    float far_plane = 100.f;
};

int surface_style(std::string_view mode, std::string_view graphical_mode, int fallback = 2);
SurfaceMatrix surface_translation(float east, float height, float north);

struct SurfaceBounds {
    float left, bottom, right, top;

    SurfaceBounds translated(float middle_x, float middle_z) const;
};

struct SurfaceRect {
    float left, top, right, bottom;

    bool intersects(SurfaceRect region) const;
};

struct SurfaceCopies {
    unsigned mask = 0;
    static constexpr std::array<float, 3> copy_shift{0.f, -1.f, 1.f};
    std::array<SurfaceRect, 3> screen{};
};

struct SurfaceView {
    SurfaceMatrix fx_map_view;
    SurfaceMatrix fx_map_projection;
    SurfaceMatrix dillen_legacy_inverse;
    std::array<float, 2> dillen_legacy_projection_scale;
    std::array<float, 4> dillen_map_parameters;
    std::array<float, 3> dillen_camera_eye;
    SurfaceMatrix dillen_vp;
    SurfaceMatrix sea_view_projection;
    std::array<float, 3> sea_camera_position;
    float height;
    float zoom;
    int level;
    int way;
    int border_picture;
    bool borders_shown;
    bool polar_visible;
    bool trees_shown;

    float shift(float middle_x) const;
    SurfaceMatrix world_at(float middle_x, float middle_z) const;
    SurfaceMatrix copy_world(float middle_x) const;
    SurfaceMatrix world_view_projection(float shift_pixels = 0.f) const;
    SurfaceMatrix water_border_wvp(float middle_x) const;
    bool project(SurfaceBounds absolute_bounds, float shift_pixels, SurfaceRect& screen) const;
    SurfaceCopies cull(SurfaceBounds absolute_bounds, float middle_x, bool sea = false) const;
    bool sees_tile(float left, float bottom, float size) const;

private:
    friend SurfaceView make_surface_view(const SurfaceSettings&, const dillen_map_camera_state&, int, int, int);
    std::array<float, 12> world_to_view_;
    float center_x_, center_y_, focal_, unit_, near_, far_;
};

SurfaceView make_surface_view(const SurfaceSettings& settings, const dillen_map_camera_state& camera,
                              int viewport_width, int viewport_height, int style);

struct BorderCorner {
    std::uint8_t country, diagonal, province;
};

struct BorderJunction {
    std::uint32_t corner;
    std::array<std::uint32_t, 4> neighbours;
    std::array<std::uint16_t, 4> sides;
    std::uint16_t centre;
    std::uint8_t cut, recolour;
};

struct ProvinceBorders {
    std::vector<std::int32_t> edges;
    std::vector<std::uint32_t> corners;
};

struct BorderTopology {
    std::vector<BorderCorner> initial;
    std::vector<BorderJunction> junctions;
    std::vector<ProvinceBorders> provinces;

    void validate() const;
};

struct SurfacePattern {
    bool paired = false;
    bool swap = false;
    float obscured = 1.f;

    static SurfacePattern resolve(std::string_view mode, std::string_view paired_mode,
                                  bool has_pattern, bool active, float scale)
    {
        if (!has_pattern || paired_mode.empty() || mode != paired_mode)
            return {};
        return {true, active, active ? scale : 1.f};
    }

    bool operator==(const SurfacePattern&) const = default;
};

struct SurfaceLookups {
    static constexpr int lookup_size = 256;
    static constexpr int raster_size = 1024;
    static constexpr int border_size = 512;

    std::vector<std::uint8_t> lookup0, lookup1, sea0, sea1, fog, borders;

    void prepare_samples(int width, int height, std::size_t province_count,
                         std::vector<std::uint16_t> sea_samples, std::vector<std::uint16_t> fog_samples);
    void set_colours(std::span<const std::uint8_t> palette, std::span<const std::uint8_t> stripes,
                     std::span<const std::uint8_t> visibility, int style, std::uint32_t selected_dense,
                     bool update_sea, SurfacePattern pattern = {});
    void set_fog(std::span<const std::uint8_t> visibility);
    void select_dense(std::uint32_t selected_dense);
    void set_borders(const BorderTopology& topology, std::span<const std::uint16_t> groups,
                     bool reset = false);

private:
    void write_lookup(std::uint32_t dense, bool selected);
    int width_ = 0, height_ = 0;
    std::size_t province_count_ = 0;
    std::uint32_t selected_ = 0;
    std::vector<std::uint16_t> sea_samples_, fog_samples_;
    std::vector<std::uint8_t> base0_, base1_;
    std::vector<BorderCorner> corners_;
    int style_ = 2;
};

}
