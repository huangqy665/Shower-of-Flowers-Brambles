using System;
using Godot;
using OpenHOI3.Content.Shaders;

namespace Dillen.Rendering;

/// <summary>
/// Preserves the original FX program and material varyings. Its D3D clip output
/// is inverted through the same legacy camera, after all packed border/surf/
/// river vertex decoding. Only final placement changes to Dillen's map embedding.
/// </summary>
public static class DillenMapShaderAdapter
{
    private static bool _registered;

    public static CSpatialShaderAdapter Adapter => new(
        "dillen-map-embedding-v2", Declarations, Placement, Clip);

    public const string ProjectionFunctions = """
const float dillen_pi = 3.14159265358979323846;
float dillen_sinc(float x) {
    return abs(x) < 0.00001 ? 1.0 - x*x/6.0 : sin(x)/x;
}
float dillen_versine(float x) {
    float s = sin(x*0.5); return 2.0*s*s;
}
vec3 dillen_project(vec2 uv) {
    float a = 2.0*dillen_pi*clamp(dillen_map_parameters.w, 0.0, 1.0);
    float s = uv.x-0.5;
    float t = (0.5-uv.y)*dillen_map_parameters.y/dillen_map_parameters.x;
    float longitude = a*s, latitude = a*t, c = cos(latitude);
    float z = a < 0.000001 ? 0.0 : -2.0*dillen_pi*(dillen_versine(latitude)+c*dillen_versine(longitude))/a;
    return vec3(2.0*dillen_pi*c*s*dillen_sinc(longitude), 2.0*dillen_pi*t*dillen_sinc(latitude), z);
}
vec3 dillen_normal(vec2 uv) {
    float a = 2.0*dillen_pi*clamp(dillen_map_parameters.w, 0.0, 1.0);
    float longitude = a*(uv.x-0.5);
    float latitude = a*(0.5-uv.y)*dillen_map_parameters.y/dillen_map_parameters.x;
    return vec3(cos(latitude)*sin(longitude), sin(latitude), cos(latitude)*cos(longitude));
}
vec3 dillen_to_linear(vec3 c) {
    return mix(c/12.92, pow((c+vec3(0.055))/1.055,vec3(2.4)), step(vec3(0.04045),c));
}
""";

    public const string CommonDeclarations = """
global uniform vec4 dillen_map_parameters;
global uniform vec3 dillen_camera_eye;
varying vec2 dillen_map_uv;
varying vec2 dillen_grid_uv;
varying vec3 dillen_surface_position;
varying vec3 dillen_surface_normal;
""";

    public static readonly string Declarations = CommonDeclarations + "\n" + """
global uniform mat4 dillen_legacy_inverse;
global uniform vec2 dillen_legacy_projection_scale;
""" + "\n" + ProjectionFunctions;

    public const string Placement = """
    // Recover view x/y/z directly from clip x/y/w. Inverting the depth
    // projection at large legacy camera heights would lose small layer offsets.
    vec4 dillen_legacy_world4 = dillen_legacy_inverse * vec4(
        POSITION.xy / dillen_legacy_projection_scale, POSITION.w, 1.0);
    vec3 dillen_legacy_world = dillen_legacy_world4.xyz / dillen_legacy_world4.w;
    dillen_map_uv = vec2((dillen_legacy_world.x+0.5)/dillen_map_parameters.x,
                        1.0-(dillen_legacy_world.z+0.5)/dillen_map_parameters.y);
    float dillen_copy_shift = MODEL_MATRIX[3].x;
    dillen_grid_uv = vec2(dillen_map_uv.x-dillen_map_parameters.z+0.5+dillen_copy_shift, dillen_map_uv.y);
    dillen_surface_normal = dillen_normal(dillen_grid_uv);
    dillen_surface_position = dillen_project(dillen_grid_uv)
        + dillen_surface_normal * (dillen_legacy_world.y*2.0*dillen_pi/dillen_map_parameters.x);
    POSITION = PROJECTION_MATRIX * VIEW_MATRIX * vec4(dillen_surface_position,1.0);
""";

    public const string Clip = """
    if (dillen_grid_uv.x < 0.0 || dillen_grid_uv.x > 1.0 || dillen_grid_uv.y < 0.0 || dillen_grid_uv.y > 1.0) { discard; }
    if (dot(dillen_surface_normal, dillen_camera_eye-dillen_surface_position) <= 0.0) { discard; }
""";

    public static void Register()
    {
        if (_registered) return;
        _registered = true;
        RenderingServer.GlobalShaderParameterAdd("dillen_map_parameters", RenderingServer.GlobalShaderParameterType.Vec4, new Vector4(1,1,0.5f,1));
        RenderingServer.GlobalShaderParameterAdd("dillen_camera_eye", RenderingServer.GlobalShaderParameterType.Vec3, new Vector3(0,0,3));
        RenderingServer.GlobalShaderParameterAdd("dillen_legacy_inverse", RenderingServer.GlobalShaderParameterType.Mat4, Projection.Identity);
        RenderingServer.GlobalShaderParameterAdd("dillen_legacy_projection_scale", RenderingServer.GlobalShaderParameterType.Vec2, Vector2.One);
        RenderingServer.GlobalShaderParameterAdd("dillen_pick_crop", RenderingServer.GlobalShaderParameterType.Vec3, new Vector3(1,0,0));
    }

    public static void Update(DillenMapView view, int width, int height, Projection legacyInverse, Vector2 legacyProjectionScale)
    {
        Register();
        RenderingServer.GlobalShaderParameterSet("dillen_map_parameters", new Vector4(width, height, (float)view.LookAtU, (float)Math.Clamp(view.Bend,0,1)));
        RenderingServer.GlobalShaderParameterSet("dillen_camera_eye", view.CameraTransform.Origin);
        RenderingServer.GlobalShaderParameterSet("dillen_legacy_inverse", legacyInverse);
        RenderingServer.GlobalShaderParameterSet("dillen_legacy_projection_scale", legacyProjectionScale);
    }
}
