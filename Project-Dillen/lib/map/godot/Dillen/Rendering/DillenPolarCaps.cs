using System;
using System.Collections.Generic;
using Godot;

namespace Dillen.Rendering;

/// <summary>Visual-only continuation of Dillen's finite latitude band; its identity is always zero.</summary>
public partial class DillenPolarCaps : MeshInstance3D
{
    private readonly ShaderMaterial _material;

    public DillenPolarCaps()
    {
        Name = "DillenPolarCaps";
        Layers = 1;
        CastShadow = ShadowCastingSetting.Off;
        CustomAabb = new Aabb(new Vector3(-1e7f,-1e7f,-1e7f),new Vector3(2e7f,2e7f,2e7f));
        _material = new ShaderMaterial { Shader = new Shader { Code = Code } };
        MaterialOverride = _material;
        const int columns=256,rows=24;
        var points = new List<Vector3>();
        var indices = new List<int>();
        foreach (float side in new[] {-1f,1f})
        {
            int first=points.Count;
            for(int y=0;y<=rows;y++) for(int x=0;x<=columns;x++)
                points.Add(new Vector3(x/(float)columns,y/(float)rows,side));
            for(int y=0;y<rows;y++) for(int x=0;x<columns;x++)
            {
                int a=first+y*(columns+1)+x,b=a+1,c=b+columns+1,d=a+columns+1;
                indices.AddRange(new[]{a,b,c,a,c,d});
            }
        }
        using var arrays = new Godot.Collections.Array();
        arrays.Resize((int)Godot.Mesh.ArrayType.Max);
        arrays[(int)Godot.Mesh.ArrayType.Vertex]=points.ToArray();
        arrays[(int)Godot.Mesh.ArrayType.Index]=indices.ToArray();
        var mesh = new ArrayMesh();
        mesh.AddSurfaceFromArrays(Godot.Mesh.PrimitiveType.Triangles,arrays);
        Mesh=mesh;
    }

    public void SetColour(Color colour) => _material.SetShaderParameter("dillen_polar_colour",colour);

    private static string Code => "shader_type spatial;\nrender_mode unshaded, cull_disabled, fog_disabled;\n"
        +DillenMapShaderAdapter.CommonDeclarations+"\n"+DillenMapShaderAdapter.ProjectionFunctions+"\n"+"""
uniform vec4 dillen_polar_colour : source_color = vec4(0.24,0.31,0.38,1.0);
void vertex() {
    float bend=clamp(dillen_map_parameters.w,0.0,1.0);
    float aspect=dillen_map_parameters.y/dillen_map_parameters.x;
    float reach=max(0.0,0.25/(max(bend,0.0001)*aspect)-0.5);
    float padding=reach*smoothstep(0.50,0.85,bend);
    float v=VERTEX.z<0.0 ? -VERTEX.y*padding : 1.0+VERTEX.y*padding;
    dillen_grid_uv=vec2(VERTEX.x,v);
    dillen_map_uv=vec2(VERTEX.x+dillen_map_parameters.z-0.5,v);
    dillen_surface_normal=dillen_normal(dillen_grid_uv);
    dillen_surface_position=dillen_project(dillen_grid_uv);
    POSITION=PROJECTION_MATRIX*VIEW_MATRIX*vec4(dillen_surface_position,1.0);
}
void fragment() {
    if(dillen_grid_uv.y>=0.0 && dillen_grid_uv.y<=1.0) { discard; }
    if(dot(dillen_surface_normal,dillen_camera_eye-dillen_surface_position)<=0.0) { discard; }
    ALBEDO=dillen_polar_colour.rgb;
}
""";
}
