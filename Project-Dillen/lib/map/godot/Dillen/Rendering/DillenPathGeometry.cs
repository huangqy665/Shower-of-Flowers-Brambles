using System;
using System.Collections.Generic;
using Godot;

namespace Dillen.Rendering;

internal readonly record struct DillenPathCut(Vector2 Left, Vector2 Right, float Column, float Progress);

internal static class DillenPathBand
{
    private const int Cuts = 20;
    private const int HeadCuts = 120;
    private const float Lead = 5f;
    private const float HalfWidth = 2f;
    private const float HeadLength = 4f;
    private const float ShaftColumn = 0.5f;

    private static Vector2 Unit(Vector2 vector, Vector2 fallback)
    {
        float length = vector.Length();
        return length > 1e-6f ? vector / length : fallback;
    }

    public static DillenPathCut[] Build(ReadOnlySpan<float> coordinates)
    {
        var control = new List<Vector2>(coordinates.Length / 2 + 2);
        var first = new Vector2(coordinates[0], coordinates[1]);
        var second = new Vector2(coordinates[2], coordinates[3]);
        var last = new Vector2(coordinates[^2], coordinates[^1]);
        var previous = new Vector2(coordinates[^4], coordinates[^3]);
        control.Add(first - Unit(second - first, Vector2.Right) * Lead);
        for (int offset = 0; offset < coordinates.Length; offset += 2)
        {
            if (offset + 3 < coordinates.Length &&
                MathF.Abs(coordinates[offset + 2] - coordinates[offset]) < 0.1f &&
                MathF.Abs(coordinates[offset + 3] - coordinates[offset + 1]) < 0.1f)
            {
                offset += 2;
                continue;
            }
            control.Add(new Vector2(coordinates[offset], coordinates[offset + 1]));
        }
        control.Add(last + Unit(last - previous, Vector2.Right) * Lead);
        if (control.Count < 4) return Array.Empty<DillenPathCut>();

        var band = new DillenPathCut[(control.Count - 3) * Cuts];
        Vector2 priorNormal = default;
        for (int leg = 1; leg + 2 < control.Count; leg++)
        {
            Vector2 Curve(float fraction) => control[leg].CubicInterpolate(
                control[leg + 1], control[leg - 1], control[leg + 2], fraction);
            for (int cut = 0; cut < Cuts; cut++)
            {
                float fraction = cut / (float)Cuts;
                Vector2 centre = Curve(fraction);
                Vector2 tangent = Curve(fraction + 1f / Cuts) - centre;
                Vector2 normal = Unit(new Vector2(tangent.Y, -tangent.X), Vector2.Up);
                Vector2 across = leg == 1 ? normal : Unit((priorNormal + normal) * 0.5f, normal);
                priorNormal = normal;
                int index = (leg - 1) * Cuts + cut;
                float column = ShaftColumn;
                if (index > band.Length - HeadCuts)
                    column += (1f - ShaftColumn) * Math.Clamp(1f - centre.DistanceTo(control[^2]) / HeadLength, 0f, 1f);
                band[index] = new DillenPathCut(centre + across * HalfWidth, centre - across * HalfWidth,
                    column, index / (float)band.Length);
            }
        }
        return band;
    }
}

internal readonly record struct DillenPathPointer(Vector2 Start, Vector2 Next, Vector2 Size);

internal readonly struct DillenPathProjection
{
    private readonly DillenMapView _view;
    private readonly Transform3D _worldToView;
    private readonly Vector2 _centre;
    private readonly double _unit, _bend, _width, _equator;
    private readonly float _focal;
    public float PixelsPerUnit { get; }

    public DillenPathProjection(DillenMapView view, int width, int height)
    {
        _view = view;
        _width = width;
        _equator = height * 0.5;
        _unit = Math.Tau / width;
        _bend = Math.Clamp(view.Bend, 0, 1);
        _worldToView = view.CameraTransform.AffineInverse();
        _centre = new Vector2(view.Viewport.X, view.Viewport.Y) * 0.5f;
        _focal = _centre.Y / MathF.Tan(Mathf.DegToRad(view.FieldOfViewDegrees) * 0.5f);
        PixelsPerUnit = view.Distance > 0 ? (float)(_focal * _unit / view.Distance) : 0f;
    }

    private Vector3 Surface(double east, double north, out Vector3 normal)
    {
        double horizontal = east * _unit;
        double vertical = north * _unit;
        if (_bend == 0)
        {
            normal = Vector3.Back;
            return new Vector3((float)horizontal, (float)vertical, 0f);
        }
        double longitude = _bend * horizontal, latitude = _bend * vertical;
        double cosine = Math.Cos(latitude);
        double depth = cosine * Math.Cos(longitude);
        normal = new Vector3((float)(cosine * Math.Sin(longitude)), (float)Math.Sin(latitude), (float)depth);
        return new Vector3((float)(normal.X / _bend), (float)(normal.Y / _bend), (float)((depth - 1) / _bend));
    }

    public bool TryPlace(DillenPathPointer pointer, out Vector2 centre, out Vector2 direction)
    {
        centre = direction = default;
        double east = pointer.Start.X - _view.LookAtU * _width;
        east -= Math.Floor(east / _width + 0.5) * _width;
        double north = pointer.Start.Y - _equator;
        Vector3 world = Surface(east, north, out Vector3 normal);
        if (normal.Dot(_view.CameraTransform.Origin - world) <= 0f) return false;
        Vector3 origin = _worldToView * world;
        float depth = -origin.Z;
        if (depth < _view.Near || depth > _view.Far) return false;
        Vector2 offset = new Vector2(origin.X, -origin.Y) * (_focal / depth);
        if (MathF.Abs(offset.X) > _centre.X + pointer.Size.X * 0.5f ||
            MathF.Abs(offset.Y) > _centre.Y + pointer.Size.Y * 0.5f) return false;

        Vector2 leg = pointer.Next - pointer.Start;
        Vector3 next = _worldToView * Surface(east + leg.X, north + leg.Y, out _);
        Vector2 heading = new Vector2(next.X * depth + origin.X * next.Z, -next.Y * depth - origin.Y * next.Z);
        if (heading.LengthSquared() <= 0f || !heading.IsFinite()) return false;
        direction = heading.Normalized();
        centre = (_centre + offset).Round();
        return true;
    }
}
