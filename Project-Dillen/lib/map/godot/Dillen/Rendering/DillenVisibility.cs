using System;
using System.Collections.Generic;
using Godot;
using OpenHOI3.Interface.Map;

namespace Dillen.Rendering;

internal sealed class DillenVisibility
{
    private readonly record struct Bounds(float X, float Z, float HalfWidth, float HalfHeight)
    {
        public static Bounds Cover(float left, float bottom, float right, float top) =>
            new((left + right) * 0.5f + 0.5f, (bottom + top) * 0.5f + 0.5f,
                (right - left) * 0.5f + 2f, (top - bottom) * 0.5f + 2f);
    }

    private sealed class Entry(MeshInstance3D mesh, Bounds bounds, float middle, bool identity, bool sea)
    {
        public readonly MeshInstance3D Mesh = mesh;
        public readonly Bounds Area = bounds;
        public readonly float Middle = middle;
        public readonly bool Identity = identity;
        public readonly bool Sea = sea;
        public readonly uint Layer = mesh.Layers;
        public MeshInstance3D? West, East;
        public int Visible;
    }

    private readonly List<Entry> _entries = new();
    private readonly List<(MeshInstance3D Mesh, Rect2 Screen)> _identity = new();
    private DillenMapView _view;
    private Transform3D _worldToView;
    private float _width, _height, _unit, _bend, _focal;
    private Vector2 _center;
    private bool _dirty;
    private uint _mask;

    public void Configure(DillenMapView view, int width, int height)
    {
        _view = view;
        _width = width;
        _height = height;
        _unit = MathF.Tau / width;
        _bend = Math.Clamp((float)view.Bend, 0f, 1f);
        _center = new Vector2(view.Viewport.X, view.Viewport.Y) * 0.5f;
        _focal = _center.Y / MathF.Tan(Mathf.DegToRad(view.FieldOfViewDegrees) * 0.5f);
        _worldToView = view.CameraTransform.Inverse();
        _dirty = true;
    }

    public void Add(MeshInstance3D mesh, float left, float bottom, float right, float top, float middle,
        bool identity = false, bool sea = false)
    {
        if (!sea) mesh.SortingOffset = -_entries.Count * 0.001f;
        _entries.Add(new Entry(mesh, Bounds.Cover(left, bottom, right, top), middle, identity, sea));
        mesh.Layers = 0;
        _dirty = true;
    }

    public void AddTile<T>(MeshInstance3D mesh, (int X, int Y) middle, T[] positions, int stride,
        bool border = false) where T : System.Numerics.INumber<T>
    {
        float left = float.MaxValue, right = float.MinValue, bottom = float.MaxValue, top = float.MinValue;
        for (int index = 0; index + 1 < positions.Length; index += stride)
        {
            float east = float.CreateTruncating(positions[index]);
            float north = float.CreateTruncating(positions[index + 1]);
            if (border)
            {
                east -= MathF.Sign(east) * 1000f;
                north -= MathF.Sign(north) * 1000f;
            }
            left = MathF.Min(left, east);
            right = MathF.Max(right, east);
            bottom = MathF.Min(bottom, north);
            top = MathF.Max(top, north);
        }
        if (left > right) { mesh.Layers = 0; return; }
        Add(mesh, left + middle.X, bottom + middle.Y, right + middle.X, top + middle.Y, middle.X, !border);
    }

    public void Remove(MeshInstance3D mesh)
    {
        _entries.RemoveAll(entry => entry.Mesh == mesh);
        _dirty = true;
    }

    public void Apply(CMapSurfaceCamera camera, uint mask)
    {
        if (!_dirty && mask == _mask) return;
        _dirty = false;
        _mask = mask;
        _identity.Clear();
        foreach (Entry entry in _entries)
        {
            if ((entry.Layer & mask) == 0) continue;
            float shift = entry.Sea ? 0f : camera.Shift(entry.Middle);
            int visible = 0;
            if (Project(entry.Area, shift, out Rect2 screen))
            {
                visible |= 1;
                if (entry.Identity) _identity.Add((entry.Mesh, screen));
            }
            if (!entry.Sea)
            {
                if (Project(entry.Area, shift - _width, out Rect2 west))
                {
                    visible |= 2;
                    entry.West ??= Wrap(entry, -1);
                    if (entry.Identity) _identity.Add((entry.West, west));
                }
                if (Project(entry.Area, shift + _width, out Rect2 east))
                {
                    visible |= 4;
                    entry.East ??= Wrap(entry, 1);
                    if (entry.Identity) _identity.Add((entry.East, east));
                }
            }
            int changed = visible ^ entry.Visible;
            if ((changed & 1) != 0) entry.Mesh.Layers = (visible & 1) != 0 ? entry.Layer : 0;
            if ((changed & 2) != 0) entry.West!.Layers = (visible & 2) != 0 ? entry.Layer : 0;
            if ((changed & 4) != 0) entry.East!.Layers = (visible & 4) != 0 ? entry.Layer : 0;
            entry.Visible = visible;
        }
    }

    private static MeshInstance3D Wrap(Entry entry, int shift)
    {
        var copy = new MeshInstance3D
        {
            Name = shift < 0 ? "DillenWrapWest" : "DillenWrapEast",
            Mesh = entry.Mesh.Mesh, MaterialOverride = entry.Mesh.MaterialOverride,
            Layers = 0, CustomAabb = entry.Mesh.CustomAabb, SortingOffset = entry.Mesh.SortingOffset,
            CastShadow = GeometryInstance3D.ShadowCastingSetting.Off, Position = new Vector3(shift, 0, 0)
        };
        entry.Mesh.AddChild(copy);
        return copy;
    }

    public IEnumerable<MeshInstance3D> IdentityMeshes(Rect2? region)
    {
        foreach (var item in _identity)
            if ((!region.HasValue || item.Screen.Intersects(region.Value)) && item.Mesh.IsVisibleInTree())
                yield return item.Mesh;
    }

    public bool SeesTile(float left, float bottom, float size)
    {
        Bounds area = Bounds.Cover(left, bottom, left + size, bottom + size);
        return Project(area, 0f, out _) || Project(area, -_width, out _) || Project(area, _width, out _);
    }

    private bool Project(Bounds area, float shift, out Rect2 screen)
    {
        screen = default;
        float east = area.X + shift - (float)_view.LookAtU * _width;
        float north = area.Z - _height * 0.5f;
        if (MathF.Abs(east) > _width * 0.5f + area.HalfWidth ||
            MathF.Abs(north) > _height * 0.5f + area.HalfHeight) return false;

        float horizontal = east * _unit;
        float vertical = north * _unit;
        float padding = 4f * _unit + 0.00002f;
        Vector3 position;
        Vector3 extent;
        if (_bend == 0f)
        {
            position = new Vector3(horizontal, vertical, 0f);
            Basis axes = _worldToView.Basis;
            extent = axes.X.Abs() * (area.HalfWidth * _unit) + axes.Y.Abs() * (area.HalfHeight * _unit)
                + axes.Z.Abs() * padding;
        }
        else
        {
            double longitude = _bend * horizontal, latitude = _bend * vertical;
            double cosine = Math.Cos(latitude);
            var normal = new Vector3((float)(cosine * Math.Sin(longitude)), (float)Math.Sin(latitude),
                (float)(cosine * Math.Cos(longitude)));
            position = new Vector3(normal.X / _bend, normal.Y / _bend,
                (float)((cosine * Math.Cos(longitude) - 1.0) / _bend));
            float arc = _unit * MathF.Sqrt(area.HalfWidth * area.HalfWidth + area.HalfHeight * area.HalfHeight);
            float radius = arc + padding;
            Vector3 eye = _view.CameraTransform.Origin - position;
            float normalSpread = MathF.Min(2f, arc * _bend + 0.00002f);
            if (normal.Dot(eye) + normalSpread * eye.Length() + radius < 0f) return false;
            extent = Vector3.One * radius;
        }

        Vector3 local = _worldToView * position;
        float near = -local.Z - extent.Z, far = -local.Z + extent.Z;
        if (far < _view.Near || near > _view.Far) return false;
        near = MathF.Max(near, _view.Near);
        float left = local.X - extent.X, right = local.X + extent.X;
        float top = -local.Y - extent.Y, bottom = -local.Y + extent.Y;
        left = _center.X + _focal * left / (left < 0 ? near : far) - 1f;
        right = _center.X + _focal * right / (right > 0 ? near : far) + 1f;
        top = _center.Y + _focal * top / (top < 0 ? near : far) - 1f;
        bottom = _center.Y + _focal * bottom / (bottom > 0 ? near : far) + 1f;
        if (right < 0 || bottom < 0 || left > _view.Viewport.X || top > _view.Viewport.Y) return false;
        screen = new Rect2(left, top, right - left, bottom - top);
        return true;
    }
}
