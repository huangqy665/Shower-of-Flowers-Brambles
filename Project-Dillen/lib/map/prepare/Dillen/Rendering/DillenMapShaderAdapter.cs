using System;
using System.Collections.Generic;
using OpenHOI3.Content.Shaders;
using OpenHOI3.Map;

namespace Dillen.Rendering;

public static class DillenMapShaderAdapter
{
    private static readonly IReadOnlyDictionary<string, string> TileParameters = new Dictionary<string, string>(StringComparer.Ordinal)
    {
        ["WorldMatrix"] = "dillen_tile_matrix(dillen_shift)",
        ["AbsoluteWorldMatrix"] = "dillen_tile_matrix(0.0)",
        ["TerrainIndexOffsetX"] = "dillen_rect.x",
        ["TerrainIndexOffsetY"] = "dillen_rect.y",
        ["TerrainIndexSizeX"] = "dillen_rect.z",
        ["TerrainIndexSizeY"] = "dillen_rect.w"
    };

    internal static CSpatialShaderAdapter For(string file, string technique, bool identity, bool overlay)
    {
        bool tiled = file.Equals("terrain_2_0.fx", StringComparison.OrdinalIgnoreCase)
            && (identity || technique == "TerrainShader_Border");
        bool indexed = tiled && identity;
        bool ribbon = overlay && file.Equals(CMapSurface.HierarchyFile, StringComparison.OrdinalIgnoreCase);
        return new CSpatialShaderAdapter(
            VertexDeclarations + "\n" + ProjectionFunctions + "\n" +
                (tiled ? TileDeclarations : "uniform float dillen_copy_shift;") +
                (indexed ? "\nflat out vec3 dillen_index_slice;" : ""),
            FragmentDeclarations + (identity ? "\n" + IdentityDeclarations : "") +
                (indexed ? "\n" + SliceDeclarations : ""),
            (indexed ? "    dillen_index_slice = vec3(dillen_rect.zw, dillen_tile.z);\n" : "") + Placement +
                (ribbon ? "\n" + RibbonCoverage : ""),
            Clip, identity ? Identity : "", !overlay,
            tiled ? TileParameters : null, indexed ? "QuadIndexTexture" : null, indexed ? "dillen_index_coordinates" : null);
    }

    private const string VertexDeclarations = """
uniform mat4 dillen_vp;
uniform vec4 dillen_map_parameters;
uniform mat4 dillen_legacy_inverse;
uniform vec2 dillen_legacy_projection_scale;
out vec2 dillen_map_uv;
out vec2 dillen_grid_uv;
out vec3 dillen_surface_position;
out vec3 dillen_surface_normal;
""";

    private const string FragmentDeclarations = """
uniform vec3 dillen_camera_eye;
in vec2 dillen_map_uv;
in vec2 dillen_grid_uv;
in vec3 dillen_surface_position;
in vec3 dillen_surface_normal;
""";

    private const string TileDeclarations = """
layout(location=8) in vec4 dillen_tile;
layout(location=9) in vec4 dillen_rect;
layout(location=10) in float dillen_shift;
mat4 dillen_tile_matrix(float shiftPixels) {
    mat4 world = mat4(1.0);
    world[3] = vec4(dillen_tile.x + shiftPixels, 0.0, dillen_tile.y, 1.0);
    return world;
}
#define dillen_copy_shift dillen_tile.w
""";

    private const string SliceDeclarations = """
flat in vec3 dillen_index_slice;
vec3 dillen_index_coordinates(sampler2DArray tiles, vec2 coordinates) {
    vec2 extent = dillen_index_slice.xy;
    vec2 pixel = clamp(coordinates * extent, vec2(0.5), extent - vec2(0.5));
    return vec3(pixel / vec2(textureSize(tiles, 0).xy), dillen_index_slice.z);
}
""";

    private const string IdentityDeclarations = """
layout(location=1) out uint denseId;
uniform usampler2D dillen_identity;
""";

    private const string Identity = """
    denseId = 0u;
    if (dillen_map_uv.y >= 0.0 && dillen_map_uv.y <= 1.0) {
        ivec2 extent = textureSize(dillen_identity, 0);
        vec2 coordinates = vec2(fract(dillen_map_uv.x), dillen_map_uv.y);
        ivec2 pixel = clamp(ivec2(floor(coordinates * vec2(extent))), ivec2(0), extent - ivec2(1));
        denseId = texelFetch(dillen_identity, pixel, 0).r;
    }
""";

    internal static CPreparedShader Polar()
    {
        const string vertex = """
#version 430 core
layout(location=0) in vec3 point;
uniform mat4 dillen_vp;
uniform vec4 dillen_map_parameters;
out vec2 dillen_grid_uv;
out vec3 dillen_surface_position;
out vec3 dillen_surface_normal;
""" + "\n" + ProjectionFunctions + "\n" + """
void main() {
    float bend = clamp(dillen_map_parameters.w, 0.0, 1.0);
    float aspect = dillen_map_parameters.y / dillen_map_parameters.x;
    float reach = max(0.0, 0.25 / (max(bend, 0.0001) * aspect) - 0.5);
    float padding = reach * smoothstep(0.50, 0.85, bend);
    float latitude = point.z < 0.0 ? -point.y * padding : 1.0 + point.y * padding;
    dillen_grid_uv = vec2(point.x, latitude);
    dillen_surface_normal = dillen_normal(dillen_grid_uv);
    dillen_surface_position = dillen_project(dillen_grid_uv);
    gl_Position = dillen_vp * vec4(dillen_surface_position, 1.0);
}
""";
        const string fragment = """
#version 430 core
layout(location=0) out vec4 color;
layout(location=1) out uint denseId;
uniform vec4 dillen_polar_colour = vec4(0.24, 0.31, 0.38, 1.0);
uniform vec3 dillen_camera_eye;
in vec2 dillen_grid_uv;
in vec3 dillen_surface_position;
in vec3 dillen_surface_normal;
""" + "\n" + CPreparedShaderWriter.ColourConversion + "\n" + """
void main() {
    if (dillen_grid_uv.y >= 0.0 && dillen_grid_uv.y <= 1.0) { discard; }
    if (dot(dillen_surface_normal, dillen_camera_eye - dillen_surface_position) <= 0.0) { discard; }
    color = vec4(fx_to_linear(dillen_polar_colour.rgb), 1.0);
    denseId = 0u;
}
""";
        const string colour = "dillen_polar_colour";
        return new CPreparedShader("Polar", "p0", vertex, fragment,
            new[] { new CShaderUniform(colour, colour, CFxType.Vector(EFxBase.Float, 4), "vec4", null, null,
                new Dictionary<string, string>()) },
            Array.Empty<CShaderTexture>(), new[] { new CShaderVertexInput("POSITION", "VERTEX", 3) },
            new CFxPassState[]
            {
                new("ZENABLE", null, "1"), new("ZWRITEENABLE", null, "1"), new("CULLMODE", null, "NONE"),
                new("ALPHABLENDENABLE", null, "0"), new("ALPHATESTENABLE", null, "0"),
                new("SRCBLEND", null, "ONE"), new("DESTBLEND", null, "ZERO"), new("PREMULTIPLY", null, "0")
            }, Array.Empty<string>());
    }

    public const string ProjectionFunctions = """
const float dillen_pi = 3.14159265358979323846;
float dillen_sinc(float angle) {
    return abs(angle) < 0.00001 ? 1.0 - angle*angle/6.0 : sin(angle)/angle;
}
float dillen_versine(float angle) {
    float halfSine = sin(angle*0.5); return 2.0*halfSine*halfSine;
}
vec3 dillen_project(vec2 uv) {
    float arc = 2.0*dillen_pi*clamp(dillen_map_parameters.w, 0.0, 1.0);
    float horizontal = uv.x-0.5;
    float vertical = (0.5-uv.y)*dillen_map_parameters.y/dillen_map_parameters.x;
    float longitude = arc*horizontal, latitude = arc*vertical, latitudeCosine = cos(latitude);
    float depth = arc < 0.000001 ? 0.0 : -2.0*dillen_pi*(dillen_versine(latitude)+latitudeCosine*dillen_versine(longitude))/arc;
    return vec3(2.0*dillen_pi*latitudeCosine*horizontal*dillen_sinc(longitude), 2.0*dillen_pi*vertical*dillen_sinc(latitude), depth);
}
vec3 dillen_normal(vec2 uv) {
    float arc = 2.0*dillen_pi*clamp(dillen_map_parameters.w, 0.0, 1.0);
    float longitude = arc*(uv.x-0.5);
    float latitude = arc*(0.5-uv.y)*dillen_map_parameters.y/dillen_map_parameters.x;
    return vec3(cos(latitude)*sin(longitude), sin(latitude), cos(latitude)*cos(longitude));
}
""";

    private const string Placement = """
    vec4 dillen_legacy_world4 = dillen_legacy_inverse * vec4(
        gl_Position.xy / dillen_legacy_projection_scale, gl_Position.w, 1.0);
    vec3 dillen_legacy_world = dillen_legacy_world4.xyz / dillen_legacy_world4.w;
    dillen_map_uv = vec2((dillen_legacy_world.x+0.5)/dillen_map_parameters.x,
                        1.0-(dillen_legacy_world.z+0.5)/dillen_map_parameters.y);
    dillen_grid_uv = vec2(dillen_map_uv.x-dillen_map_parameters.z+0.5+dillen_copy_shift, dillen_map_uv.y);
    dillen_surface_normal = dillen_normal(dillen_grid_uv);
    dillen_surface_position = dillen_project(dillen_grid_uv)
        + dillen_surface_normal * (dillen_legacy_world.y*2.0*dillen_pi/dillen_map_parameters.x);
    gl_Position = dillen_vp * vec4(dillen_surface_position,1.0);
""";

    private const string RibbonCoverage = """
    vec2 dillen_half_screen = CUSTOM1.zw;
    vec2 dillen_axis_uv = dillen_grid_uv - CUSTOM1.xy * vec2(1.0, -1.0) / dillen_map_parameters.xy;
    vec3 dillen_axis_normal = dillen_normal(dillen_axis_uv);
    vec3 dillen_axis_world = dillen_project(dillen_axis_uv)
        + dillen_axis_normal * (dillen_legacy_world.y*2.0*dillen_pi/dillen_map_parameters.x);
    vec4 dillen_axis = dillen_vp * vec4(dillen_axis_world, 1.0);
    vec3 dillen_east = vec3(dillen_axis_normal.z, 0.0, -dillen_axis_normal.x);
    if (dillen_axis.w > 0.0 && gl_Position.w > 0.0 && length(dillen_east) > 0.00001) {
        vec3 dillen_north = normalize(cross(dillen_axis_normal, dillen_east));
        vec4 dillen_along = dillen_vp * vec4(CUSTOM1.x * dillen_north - CUSTOM1.y * dillen_east, 0.0);
        vec2 dillen_direction = (dillen_along.xy * dillen_axis.w - dillen_axis.xy * dillen_along.w) * dillen_half_screen;
        if (length(dillen_direction) > 0.00001) {
            vec2 dillen_side = normalize(vec2(dillen_direction.y, -dillen_direction.x));
            vec2 dillen_offset = (gl_Position.xy/gl_Position.w - dillen_axis.xy/dillen_axis.w) * dillen_half_screen;
            float dillen_expand = max(0.0, 0.75 - dot(dillen_offset, dillen_side));
            gl_Position.xy += dillen_side * dillen_expand * gl_Position.w / dillen_half_screen;
        }
    }
""";

    public const string Clip = """
    if (dillen_grid_uv.x < 0.0 || dillen_grid_uv.x > 1.0 || dillen_grid_uv.y < 0.0 || dillen_grid_uv.y > 1.0) { discard; }
    if (dot(dillen_surface_normal, dillen_camera_eye-dillen_surface_position) <= 0.0) { discard; }
""";
}
