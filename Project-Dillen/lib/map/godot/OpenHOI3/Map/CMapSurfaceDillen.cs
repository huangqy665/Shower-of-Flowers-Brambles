using System;
using System.Collections.Generic;
using System.Linq;
using Dillen.Rendering;
using Godot;
using OpenHOI3.Content.Shaders;
using OpenHOI3.Interface.Map;

namespace OpenHOI3.Map;

/// <summary>Dillen's presentation boundary around the unchanged upstream material and geometry algorithms.</summary>
public partial class CMapSurface
{
    public event Action<ShaderMaterial, string, Variant>? DillenMaterialChanged;
    public ulong DillenViewRevision { get; private set; }
    public Camera3D DillenCamera => _camera3D;
    public DillenMapView? DillenView { get; private set; }
    public int DillenWidth => _map.Width;
    public int DillenHeight => _map.Height;
    private DillenPolarCaps? _dillenPolarCaps;
    private Color? _dillenPolarColour;
    private bool _dillenInitialized;
    private bool _changingView;
    private Exception? _dillenInitializationError;

    /// <summary>
    /// Call immediately after AddChild. Godot can report a managed _Ready exception
    /// without propagating it through AddChild; a partially built map is not ready.
    /// </summary>
    public void EnsureDillenReady()
    {
        if (_dillenInitializationError is { } error)
            throw new InvalidOperationException("Map surface initialization failed: " + error.Message,error);
        if (!_dillenInitialized)
            throw new InvalidOperationException("The map surface has not completed initialization.");
    }

    private void CreateDillenPolarCaps()
    {
        _dillenPolarCaps = new DillenPolarCaps();
        if (_dillenPolarColour is { } colour) _dillenPolarCaps.SetColour(colour);
        AddChild(_dillenPolarCaps);
    }

    public void SetDillenPolarColour(Color colour)
    {
        _dillenPolarColour = colour;
        _dillenPolarCaps?.SetColour(colour);
    }

    public void SetDillenView(DillenMapView view)
    {
        if (view.Viewport.X <= 0 || view.Viewport.Y <= 0 || !IsInsideTree()) return;
        EnsureDillenReady();
        if (DillenView == view) return;
        DillenView = view;
        DillenViewRevision++;
        _camera3D.Transform = view.CameraTransform;
        _camera3D.Fov = view.FieldOfViewDegrees;
        _camera3D.Near = view.Near;
        _camera3D.Far = view.Far;

        // A legacy flat camera is still fed to the original effects. Its output
        // is inverted in the adapter before final Dillen placement, preserving
        // original sampling, packed-vertex decoding and surface-height offsets.
        float height = MathF.Max(0.001f, (float)view.Distance*_map.Width/(2f*MathF.PI));
        float zoom = view.Viewport.Y/(height*2f*MathF.Tan(CMapSurfaceCamera.FieldOfView/2f));
        _culling.Configure(view, _map.Width, _map.Height);
        _changingView = true;
        try
        {
            var previous = _camera;
            SetView(new Vector2((float)view.LookAtU*_map.Width, (float)view.LookAtV*_map.Height), zoom, new Vector2(view.Viewport.X,view.Viewport.Y));
            if (ReferenceEquals(previous, _camera)) ApplyTrees();
        }
        finally { _changingView = false; }
        if (_dillenPolarCaps is { } caps)
            caps.Visible = view.Bend > 0.5 && view.Bend * _map.Height < 0.5 * _map.Width;
        UpdateVisibility();
        if (_camera is { } legacy)
        {
            DillenMapShaderAdapter.Update(view,_map.Width,_map.Height,Matrix(legacy.ViewAt).Inverse(),
                new Vector2(legacy.Projection[0],legacy.Projection[5]));
        }
    }

    /// <summary>Actual active colour-surface meshes for an identity pass; decorative layers never replace province identity.</summary>
    public IEnumerable<MeshInstance3D> DillenIdentityMeshes(Rect2? region = null)
    {
        foreach (var mesh in _culling.IdentityMeshes(region)) yield return mesh;
        if (_dillenPolarCaps is { } caps && caps.IsVisibleInTree()) yield return caps;
    }

    private void UpdateVisibility()
    {
        if (!_changingView && DillenView.HasValue && _camera is { } camera)
            _culling.Apply(camera, _camera3D.CullMask);
    }

    /// <summary>
    /// Refines the upstream land triangles while preserving every input semantic.
    /// Cache triangles stay within one province, so interpolating their constant
    /// province-byte attribute does not synthesize another ID. An edge cache gives
    /// neighbouring triangles exactly the same new vertices.
    /// </summary>
    private static CMeshArrays FillLand(float maxEdge, ushort[] indices, int count,
        CGodotShader? translation, Func<string,int,Vector4?> source)
    {
        if (count == 0 || translation is null) return Fill(indices,count,translation,source);
        string[] semantics = translation.Inputs.Select(input=>input.Semantic).Append("POSITION").Distinct().ToArray();
        var attributes = semantics.ToDictionary(name=>name,
            name=>Enumerable.Range(0,count).Select(i=>source(name,i) ?? new Vector4(0,0,0,1)).ToList());
        List<Vector4> positions = attributes["POSITION"];
        var midpoints = new Dictionary<(int,int),int>();
        var pending = new Stack<(int A,int B,int C)>();
        var result = new List<int>(indices.Length);
        float squared = MathF.Max(0.0001f,maxEdge*maxEdge);
        int Midpoint(int a,int b)
        {
            var key = a < b ? (a,b) : (b,a);
            if (midpoints.TryGetValue(key,out int found)) return found;
            int index = positions.Count;
            foreach (List<Vector4> values in attributes.Values) values.Add((values[a]+values[b])*0.5f);
            midpoints.Add(key,index);
            return index;
        }
        float Edge(int a,int b)
        {
            Vector4 delta = positions[a]-positions[b];
            return delta.X*delta.X+delta.Y*delta.Y;
        }
        for (int i = 0; i+2 < indices.Length; i+=3)
        {
            pending.Push((indices[i],indices[i+1],indices[i+2]));
            while (pending.TryPop(out var triangle))
            {
                int a=triangle.A,b=triangle.B,c=triangle.C;
                float ab=Edge(a,b),bc=Edge(b,c),ca=Edge(c,a);
                if (MathF.Max(ab,MathF.Max(bc,ca)) <= squared)
                {
                    result.Add(a); result.Add(b); result.Add(c);
                }
                else if (ab >= bc && ab >= ca)
                {
                    int m=Midpoint(a,b); pending.Push((a,m,c)); pending.Push((m,b,c));
                }
                else if (bc >= ca)
                {
                    int m=Midpoint(b,c); pending.Push((a,b,m)); pending.Push((a,m,c));
                }
                else
                {
                    int m=Midpoint(c,a); pending.Push((a,b,m)); pending.Push((m,b,c));
                }
                if (positions.Count > 4_000_000) throw new InvalidOperationException("Map tile exceeds the curved mesh vertex budget.");
            }
        }
        return Fill(result.ToArray(),positions.Count,translation,(semantic,index)=>attributes.TryGetValue(semantic,out var values)?values[index]:null);
    }
}
