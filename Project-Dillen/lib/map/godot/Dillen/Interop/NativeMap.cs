using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace Dillen.Map.Interop;

/// <summary>Owned C ABI session. Rendering never reads a C++ object layout.</summary>
public sealed unsafe partial class NativeMap : IDisposable
{
    private const string Library = "dillen_map_bridge";
    private static string? _libraryPath;
    private IntPtr _handle;
    static NativeMap() => NativeLibrary.SetDllImportResolver(typeof(NativeMap).Assembly, ResolveLibrary);

    private static IntPtr ResolveLibrary(string name, Assembly assembly, DllImportSearchPath? searchPath)
    {
        if (name != Library) return IntPtr.Zero;
        string? explicitPath = _libraryPath ?? Environment.GetEnvironmentVariable("DILLEN_MAP_NATIVE");
        if (!string.IsNullOrEmpty(explicitPath)) return NativeLibrary.Load(Path.GetFullPath(explicitPath));
        string file = OperatingSystem.IsWindows() ? "dillen_map_bridge.dll"
            : OperatingSystem.IsMacOS() ? "libdillen_map_bridge.dylib" : "libdillen_map_bridge.so";
        foreach (string directory in new[] { AppContext.BaseDirectory, Path.Combine(AppContext.BaseDirectory, "native"),
                     Path.Combine(Godot.ProjectSettings.GlobalizePath("res://"), "native") })
        {
            string path = Path.Combine(directory, file);
            if (File.Exists(path)) return NativeLibrary.Load(path);
        }
        return IntPtr.Zero;
    }

    public NativeMap(string? libraryPath = null)
    {
        if (_libraryPath is not null && libraryPath is not null && _libraryPath != libraryPath)
            throw new InvalidOperationException("A different native map library is already loaded in this process.");
        _libraryPath ??= libraryPath;
        if (dillen_map_abi_version() != 1) throw new InvalidOperationException("Unsupported Dillen map ABI.");
        _handle = dillen_map_create();
        if (_handle == IntPtr.Zero) throw new InvalidOperationException("Could not create the Dillen map session.");
    }

    public void Dispose()
    {
        if (_handle == IntPtr.Zero) return;
        dillen_map_destroy(_handle);
        _handle = IntPtr.Zero;
        GC.SuppressFinalize(this);
    }

    private void Check(int status)
    {
        ObjectDisposedException.ThrowIf(_handle == IntPtr.Zero, this);
        if (status == 0) throw new InvalidOperationException(Marshal.PtrToStringUTF8(dillen_map_error(_handle)) ?? "Native map operation failed.");
    }

    public void Prepare(string session, string contentRoot) => Check(dillen_map_prepare(_handle, session, contentRoot));
    public void Select(int year, int month = 1, int day = 1) => Check(dillen_map_select(_handle, year, month, day));
    public void Begin() => Check(dillen_map_begin(_handle));
    public void SetPaused(bool paused) => Check(dillen_map_set_paused(_handle, paused ? 1u : 0u));
    public ulong Advance(ulong ticks)
    {
        Check(dillen_map_advance(_handle, ticks, out ulong completed));
        return completed;
    }
    public void Refresh(string? mode = null) => Check(dillen_map_refresh(_handle, mode));
    public Info GetInfo()
    {
        Info value = new() { StructSize = (uint)sizeof(Info) };
        Check(dillen_map_get_info(_handle, ref value));
        return value;
    }
    public (ulong Palette, ulong Groups, ulong Mode) LayerVersions()
    {
        Check(dillen_map_layer_versions(_handle, out ulong palette, out ulong groups, out ulong mode));
        return (palette, groups, mode);
    }
    public (ulong Paths, ulong Revision, uint Count, Godot.Rect2I Box) OverlayDetails()
    {
        Check(dillen_map_overlay_details(_handle,out ulong paths,out ulong revision,out uint count,
            out int left,out int top,out int width,out int height));
        return (paths,revision,count,new Godot.Rect2I(left,top,width,height));
    }

    public void CancelGesture() => Check(dillen_map_cancel_gesture(_handle));

    public (ulong Selection, ulong Links) OverlayState()
    {
        Check(dillen_map_overlay_state(_handle, out ulong selection, out ulong links));
        return (selection, links);
    }
    public JsonDocument Metadata()
    {
        string text = Marshal.PtrToStringUTF8(dillen_map_metadata_json(_handle))
            ?? throw new InvalidOperationException("Native map metadata is unavailable.");
        return JsonDocument.Parse(text);
    }
    public T[] ReadBuffer<T>(uint kind, uint resource = 0) where T : unmanaged
    {
        Buffer view = new() { StructSize = (uint)sizeof(Buffer) };
        Check(dillen_map_get_buffer(_handle, kind, resource, ref view));
        if (view.ByteCount == 0) return Array.Empty<T>();
        if (view.Data == IntPtr.Zero || view.ByteCount % (ulong)sizeof(T) != 0 || view.ByteCount / (ulong)sizeof(T) > int.MaxValue)
            throw new InvalidDataException("Invalid native map buffer shape.");
        return new ReadOnlySpan<T>((void*)view.Data, checked((int)(view.ByteCount / (ulong)sizeof(T)))).ToArray();
    }
    public void ReleaseResource(uint resource) => Check(dillen_map_release_resource(_handle, resource));
    public void ConfigureCamera(uint width, uint height) => Check(dillen_map_camera_configure(_handle, width, height));
    public void ResetCamera(double u, double v, double distance, double bend) => Check(dillen_map_camera_reset(_handle, u, v, distance, bend));
    public void Drag(double dx, double dy) => Check(dillen_map_camera_drag(_handle, dx, dy));
    public void Zoom(double notches, uint anchor = 0) => Check(dillen_map_camera_zoom(_handle, notches, anchor));
    public void Pan(double du, double dv) => Check(dillen_map_camera_pan(_handle, du, dv));
    public void Bend(double value, bool relative = false) => Check(dillen_map_camera_bend(_handle, value, relative ? 1u : 0u));
    public Camera GetCamera(uint width, uint height)
    {
        Camera value = new() { StructSize = (uint)sizeof(Camera) };
        Check(dillen_map_get_camera(_handle, width, height, ref value));
        return value;
    }
    public Pick ResolvePick(uint dense, bool select)
    {
        Pick value = new() { StructSize = (uint)sizeof(Pick) };
        Check(dillen_map_pick(_handle, dense, select ? 1u : 0u, ref value));
        return value;
    }
    public (double[] Position, double[] Normal) Project(double u, double v, double bend)
    {
        double[] position = new double[3], normal = new double[3];
        fixed (double* p = position, n = normal) Check(dillen_map_project(_handle, u, v, bend, p, n));
        return (position, normal);
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Info
    {
        public uint StructSize, AbiVersion, Width, Height, ProvinceCount, ResourceCount, ModeCount, SelectedDense;
        public uint Prepared, WorldSelected, Begun, Paused;
        public ulong Publication, StateRevision;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct Buffer
    {
        public uint StructSize, ElementSize;
        public IntPtr Data;
        public ulong ElementCount, ByteCount;
        public uint Width, Height, Layers, Reserved;
    }
    [StructLayout(LayoutKind.Sequential)]
    public struct Camera
    {
        public uint StructSize, AbiVersion;
        public double LookAtU, LookAtV, Distance, Bend, OrientationV, MapAspect, MapOffset, LatitudeDegrees, PolarPadding;
        public uint OrientationLocked, Mode;
        public fixed double ViewRowMajor[16];
        public fixed float GlViewProjection[16];

        /// <summary>Use the native mathematical view; Godot owns backend-specific clip conventions.</summary>
        public Godot.Transform3D WorldTransform()
        {
            fixed (double* m = ViewRowMajor)
                return new Godot.Transform3D(new Godot.Basis(
                        new Godot.Vector3((float)m[0], (float)m[4], (float)m[8]),
                        new Godot.Vector3((float)m[1], (float)m[5], (float)m[9]),
                        new Godot.Vector3((float)m[2], (float)m[6], (float)m[10])),
                    new Godot.Vector3((float)m[3], (float)m[7], (float)m[11])).AffineInverse();
        }
    }
    [StructLayout(LayoutKind.Sequential)]
    public struct Pick
    {
        public uint StructSize, DenseIndex, SourceId, Resolved;
        public ulong EntityId;
        public double CentroidU, CentroidV;
    }

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern uint dillen_map_abi_version();
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern IntPtr dillen_map_create();
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern void dillen_map_destroy(IntPtr handle);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern IntPtr dillen_map_error(IntPtr handle);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_prepare(IntPtr handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string session, [MarshalAs(UnmanagedType.LPUTF8Str)] string contentRoot);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_select(IntPtr handle, int year, int month, int day);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_begin(IntPtr handle);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_set_paused(IntPtr handle, uint paused);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_advance(IntPtr handle, ulong ticks, out ulong completed);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_refresh(IntPtr handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string? mode);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_get_info(IntPtr handle, ref Info output);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_layer_versions(IntPtr handle, out ulong palette, out ulong groups, out ulong mode);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_overlay_state(IntPtr handle, out ulong selection, out ulong links);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_overlay_details(IntPtr handle,
        out ulong paths, out ulong revision, out uint count, out int left, out int top, out int width, out int height);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_cancel_gesture(IntPtr handle);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern IntPtr dillen_map_metadata_json(IntPtr handle);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_get_buffer(IntPtr handle, uint kind, uint resource, ref Buffer output);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_release_resource(IntPtr handle, uint resource);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_camera_configure(IntPtr handle, uint width, uint height);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_camera_reset(IntPtr handle, double u, double v, double distance, double bend);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_camera_drag(IntPtr handle, double dx, double dy);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_camera_zoom(IntPtr handle, double notches, uint dense);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_camera_pan(IntPtr handle, double du, double dv);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_camera_bend(IntPtr handle, double value, uint relative);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_get_camera(IntPtr handle, uint width, uint height, ref Camera output);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_project(IntPtr handle, double u, double v, double bend, double* position, double* normal);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] private static extern int dillen_map_pick(IntPtr handle, uint dense, uint select, ref Pick output);
}
