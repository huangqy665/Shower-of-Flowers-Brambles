using System;
using System.Collections.Generic;
using Dillen.Rendering;
using Godot;
using OpenHOI3.Content;
using OpenHOI3.Content.Shaders;
using OpenHOI3.Interface.Map;

namespace OpenHOI3.Map;

public partial class CMapSurface
{
    private sealed class PathStrip(float[] points, ArrayMesh mesh, ShaderMaterial material, float west, float east)
        : IDisposable
    {
        public readonly float[] Points = points;
        public readonly ArrayMesh Mesh = mesh;
        public readonly ShaderMaterial Material = material;
        public readonly float West = west, East = east;
        public readonly List<MeshInstance3D> Copies = new();
        public Texture2D? Picture;
        public float Progress = float.NaN;

        public void Dispose()
        {
            foreach (MeshInstance3D instance in Copies)
            {
                instance.Mesh = null;
                instance.MaterialOverride = null;
                instance.QueueFree();
            }
            Mesh.Dispose();
            Material.Dispose();
        }
    }

    private readonly List<DillenPathPointer> _pathPointers = new();
    private readonly List<PathStrip> _pathStrips = new();
    private CDirectorySettings? _pathDirectories;
    private DillenPathGraphics? _pathGraphics;
    private Node2D? _pointerCanvas;
    private float[] _pathSnapshot = Array.Empty<float>();
    private ulong _pathViewRevision;
    internal int DillenPointerCount => _pathPointers.Count;
    internal int DillenPathCount => _pathStrips.Count;

    public void SetupDillenPaths(CDirectorySettings directories)
    {
        if (_pointerCanvas is not null) return;
        _pathDirectories = directories;
        _pointerCanvas = new Node2D
        {
            Name = "DillenPathPointers",
            TextureFilter = CanvasItem.TextureFilterEnum.LinearWithMipmaps
        };
        _pointerCanvas.Draw += DrawDillenPointers;
        AddChild(_pointerCanvas);
        TreeExiting += ReleaseDillenPaths;
    }

    public void SetDillenPaths(float[] paths)
    {
        if (_pointerCanvas is null || _pathDirectories is null) return;
        bool changed = !ReferenceEquals(_pathSnapshot, paths);
        if (!changed && _pathViewRevision == DillenViewRevision) return;
        _pathViewRevision = DillenViewRevision;
        if (changed)
        {
            if (_pathGraphics is null && paths.Length != 0)
            {
                _pathGraphics = new DillenPathGraphics(_pathDirectories, _gui, OverlayStates);
                _pointerCanvas.Material = _pathGraphics.PointerMaterial;
            }
            _pathSnapshot = paths;
            _pathPointers.Clear();
            if (_pathGraphics is not null) ReadDillenPaths(paths, _pathGraphics);
        }

        _pointerCanvas.Visible = _pathPointers.Count != 0 && DillenView.HasValue;
        if (_pointerCanvas.Visible) _pointerCanvas.QueueRedraw();
        if (_pathStrips.Count == 0 || _pathGraphics is null || DillenView is not { } view || _camera is null)
            return;
        Projection transform = Matrix(CD3DMatrix.Multiply(_camera.ViewAt, _camera.Projection));
        foreach (PathStrip strip in _pathStrips)
        {
            Set(strip.Material, _pathGraphics.Translations, "WorldViewProjectionMatrix", transform);
            PlaceDillenPath(strip, view);
        }
    }

    private void ReadDillenPaths(ReadOnlySpan<float> input, DillenPathGraphics graphics)
    {
        const int header = 6;
        int used = 0;
        while (input.Length >= header)
        {
            float count = input[0];
            if (!float.IsFinite(count) || count < 2 || count != MathF.Truncate(count) ||
                count > (input.Length - header) / 2) break;
            bool selected = input[1] == 1f;
            float progress = input[2];
            int type = (int)input[3];
            var size = new Vector2(input[4], input[5]);
            ReadOnlySpan<float> points = input.Slice(header, (int)count * 2);
            input = input[(header + points.Length)..];
            var start = new Vector2(points[0], points[1]);
            var next = new Vector2(points[2], points[3]);
            if (!start.IsFinite() || !next.IsFinite()) continue;
            if (graphics.Pointer is not null && start != next && size.IsFinite() && size.X > 0 && size.Y > 0)
                _pathPointers.Add(new DillenPathPointer(start, next, size));

            if (!selected || !float.IsFinite(progress) || graphics.BandShader is null ||
                graphics.Translations[0] is not { } translation || graphics.Picture(type) is not { } texture)
                continue;
            if (used == _pathStrips.Count || !points.SequenceEqual(_pathStrips[used].Points))
            {
                if (!FinitePoints(points)) continue;
                DillenPathCut[] cuts = DillenPathBand.Build(points);
                if (cuts.Length < 2) continue;
                var replacement = CreateDillenPath(points, cuts, graphics.BandShader, translation);
                if (used == _pathStrips.Count)
                    _pathStrips.Add(replacement);
                else
                {
                    _pathStrips[used].Dispose();
                    _pathStrips[used] = replacement;
                }
            }

            PathStrip strip = _pathStrips[used++];
            if (strip.Picture != texture)
            {
                SetTexture(strip.Material, graphics.Translations, "tex0", texture);
                strip.Picture = texture;
            }
            progress = Math.Clamp(progress, 0f, 1f);
            if (strip.Progress != progress)
            {
                Set(strip.Material, graphics.Translations, "CurrentProgress", progress);
                strip.Progress = progress;
            }
        }
        while (_pathStrips.Count > used)
        {
            _pathStrips[^1].Dispose();
            _pathStrips.RemoveAt(_pathStrips.Count - 1);
        }
    }

    private static bool FinitePoints(ReadOnlySpan<float> points)
    {
        foreach (float coordinate in points)
            if (!float.IsFinite(coordinate)) return false;
        return true;
    }

    private static PathStrip CreateDillenPath(ReadOnlySpan<float> points, DillenPathCut[] cuts,
        Shader shader, CGodotShader translation)
    {
        var indices = new int[(cuts.Length - 1) * 6];
        float west = float.PositiveInfinity, east = float.NegativeInfinity;
        for (int index = 0; index < cuts.Length; index++)
        {
            west = MathF.Min(west, MathF.Min(cuts[index].Left.X, cuts[index].Right.X));
            east = MathF.Max(east, MathF.Max(cuts[index].Left.X, cuts[index].Right.X));
            if (index + 1 == cuts.Length) break;
            int edge = index * 2, offset = index * 6;
            indices[offset] = edge;
            indices[offset + 1] = edge + 1;
            indices[offset + 2] = edge + 2;
            indices[offset + 3] = edge + 1;
            indices[offset + 4] = edge + 3;
            indices[offset + 5] = edge + 2;
        }
        var mesh = Commit(Fill(indices, cuts.Length * 2, translation, (semantic, vertex) =>
        {
            DillenPathCut cut = cuts[vertex / 2];
            bool left = (vertex & 1) == 0;
            Vector2 point = left ? cut.Left : cut.Right;
            return semantic switch
            {
                "POSITION" => new Vector4(point.X - 0.5f, 0f, point.Y - 0.5f, 1f),
                "TEXCOORD0" => new Vector4(cut.Progress, 0f, 0f, 1f),
                "TEXCOORD1" => new Vector4(cut.Column, left ? 0f : 0.5f, 0f, 1f),
                _ => null
            };
        }));
        var material = new ShaderMaterial { Shader = shader, RenderPriority = HierarchyPriority + 1 };
        return new PathStrip(points.ToArray(), mesh, material, west, east);
    }

    private void PlaceDillenPath(PathStrip strip, DillenMapView view)
    {
        double centre = view.LookAtU * _map.Width;
        double middle = (strip.West + strip.East) * 0.5;
        double nearest = Math.Round((centre - middle) / _map.Width);
        int used = 0;
        for (int copy = -1; copy <= 1; copy++)
        {
            float shift = (float)(nearest + copy);
            double distance = shift * _map.Width - centre;
            if (strip.East + distance < -_map.Width * 0.5 || strip.West + distance > _map.Width * 0.5)
                continue;
            if (used == strip.Copies.Count)
            {
                MeshInstance3D instance = Instance("DillenPath", strip.Mesh, strip.Material);
                _overlays.AddChild(instance);
                strip.Copies.Add(instance);
            }
            MeshInstance3D visible = strip.Copies[used++];
            visible.Position = new Vector3(shift, 0f, 0f);
            visible.Visible = true;
        }
        for (int index = used; index < strip.Copies.Count; index++) strip.Copies[index].Visible = false;
    }

    private void DrawDillenPointers()
    {
        if (_pointerCanvas is not { } canvas || _pathGraphics is not { Pointer: { } texture } graphics ||
            DillenView is not { } view) return;
        var projection = new DillenPathProjection(view, _map.Width, _map.Height);
        float half = graphics.PointerScale * projection.PixelsPerUnit;
        float radius = graphics.PointerOffset * projection.PixelsPerUnit;
        if (!(half > 0f) || !float.IsFinite(half) || !float.IsFinite(radius)) return;
        var destination = new Rect2(-half, -half, 2f * half, 2f * half);
        foreach (DillenPathPointer pointer in _pathPointers)
        {
            if (!projection.TryPlace(pointer, out Vector2 centre, out Vector2 direction)) continue;
            float edge = 0.5f / MathF.Max(MathF.Abs(direction.X) / pointer.Size.X, MathF.Abs(direction.Y) / pointer.Size.Y);
            float offset = MathF.Max(radius, edge + half);
            canvas.DrawSetTransform(centre + direction * offset, direction.Angle(), Vector2.One);
            canvas.DrawTextureRectRegion(texture, destination, graphics.PointerFrame);
        }
        canvas.DrawSetTransform(Vector2.Zero, 0f, Vector2.One);
    }

    private void ReleaseDillenPaths()
    {
        TreeExiting -= ReleaseDillenPaths;
        if (_pointerCanvas is { } canvas)
        {
            canvas.Draw -= DrawDillenPointers;
            canvas.Material = null;
            canvas.QueueFree();
            _pointerCanvas = null;
        }
        foreach (PathStrip strip in _pathStrips) strip.Dispose();
        _pathStrips.Clear();
        _pathPointers.Clear();
        _pathGraphics?.Dispose();
        _pathGraphics = null;
        _pathSnapshot = Array.Empty<float>();
        _pathDirectories = null;
    }
}
