using System;
using System.Collections.Generic;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using Godot;
using OpenHOI3.Map;

namespace Dillen.Rendering;

/// <summary>
/// Identity pass over the very same visible land/beach/sea meshes and FX vertex
/// programs. Its private viewport has no AA, scaling, exposure or colour effects.
/// Dense indices travel as two explicitly encoded bytes, with a third checksum
/// byte; the original integer raster remains authoritative. No political colour
/// or guessed entity ID is involved.
/// </summary>
public partial class DillenMapPicking : Node
{
    private const int TargetSize = 9;
    private readonly CancellationTokenSource _lifetime = new();
    private CMapSurface? _surface;
    private SubViewport? _viewport;
    private Camera3D? _camera;
    private ImageTexture? _indices;
    private readonly Dictionary<Shader, Shader> _shaders = new();
    private readonly Dictionary<ShaderMaterial, ShaderMaterial> _materials = new();
    private readonly Dictionary<MeshInstance3D, MeshInstance3D> _meshes = new();
    private HashSet<MeshInstance3D> _active = new(), _next = new();
    private Vector2I? _requested;
    private bool _reading;
    private int _clickWaiters;
    private bool _closing;

    public ushort LastDenseIndex { get; private set; }
    public Vector2I LastPixel { get; private set; }
    public ulong LastViewRevision { get; private set; }
    public event Action<ushort, Vector2I, ulong>? PickCompleted;

    /// <param name="raster">Dillen's top-to-bottom dense province-index raster, including zero for no province.</param>
    public void Setup(CMapSurface surface, ReadOnlySpan<ushort> raster, int width, int height)
    {
        if (_surface is not null) throw new InvalidOperationException("Picker is already attached.");
        if (width <= 0 || height <= 0 || raster.Length != checked(width*height))
            throw new ArgumentException("Province raster dimensions do not match its pixels.");
        _surface = surface;
        byte[] encoded = new byte[checked(raster.Length*4)];
        for (int i = 0; i < raster.Length; i++)
        {
            byte low = (byte)raster[i], high = (byte)(raster[i] >> 8);
            encoded[4*i] = low;
            encoded[4*i+1] = high;
            encoded[4*i+2] = unchecked((byte)(low+17*high));
            encoded[4*i+3] = 255;
        }
        using Image image = Image.CreateFromData(width,height,false,Image.Format.Rgba8,encoded);
        _indices = ImageTexture.CreateFromImage(image);
        _viewport = new SubViewport
        {
            Name = "ProvinceIdentity", OwnWorld3D = true, TransparentBg = false,
            Size = new Vector2I(TargetSize,TargetSize), Disable3D = false, HandleInputLocally = false,
            Msaa3D = Viewport.Msaa.Disabled, ScreenSpaceAA = Viewport.ScreenSpaceAAEnum.Disabled,
            UseTaa = false, UseDebanding = false, UseHdr2D = false, Scaling3DScale = 1,
            Scaling3DMode = Viewport.Scaling3DModeEnum.Bilinear,
            RenderTargetClearMode = SubViewport.ClearMode.Always,
            RenderTargetUpdateMode = SubViewport.UpdateMode.Disabled,
        };
        AddChild(_viewport);
        _camera = new Camera3D
        {
            Name = "IdentityCamera", Current = true, CullMask = 1, KeepAspect = Camera3D.KeepAspectEnum.Height,
            Environment = new Godot.Environment
            {
                BackgroundMode = Godot.Environment.BGMode.Color, BackgroundColor = Colors.Black,
                TonemapMode = Godot.Environment.ToneMapper.Linear, TonemapExposure = 1,
                AdjustmentEnabled = false, GlowEnabled = false, FogEnabled = false,
                VolumetricFogEnabled = false,
            },
        };
        _viewport.AddChild(_camera);
        surface.DillenMaterialChanged += OnMaterialChanged;
    }

    public void RequestPick(Vector2I physicalPixel)
    {
        _requested = physicalPixel;
        if (!_reading && _clickWaiters == 0) DrainRequests();
    }

    private async void DrainRequests()
    {
        if (_reading || _closing || _clickWaiters != 0) return;
        _reading = true;
        try
        {
            while (_requested is { } pixel && !_closing && _clickWaiters == 0)
            {
                _requested = null;
                ulong revision = _surface?.DillenViewRevision ?? 0;
                ushort dense = await ReadOne(pixel, revision);
                if (_closing) break;
                if (_surface?.DillenViewRevision != revision || _requested.HasValue || _clickWaiters != 0) continue;
                LastDenseIndex = dense;
                LastPixel = pixel;
                LastViewRevision = revision;
                PickCompleted?.Invoke(dense,pixel,LastViewRevision);
            }
        }
        catch (Exception error) { if (!_closing) GD.PushError("Province readback: " + error.Message); }
        finally { _reading = false; }
    }

    /// <summary>A click can await the next completed GPU identity frame. Call on Godot's main thread.</summary>
    public async Task<ushort> PickAsync(Vector2I physicalPixel)
    {
        if (_closing) return 0;
        ulong revision = _surface?.DillenViewRevision ?? 0;
        _clickWaiters++;
        try
        {
            // A click takes precedence over a stream of hover requests.
            while (_reading && !_closing) await ToSignal(GetTree(), SceneTree.SignalName.ProcessFrame);
            if (_closing || _surface?.DillenViewRevision != revision) return 0;
            _reading = true;
            try
            {
                ushort dense = await ReadOne(physicalPixel, revision);
                if (_closing || _surface?.DillenViewRevision != revision) return 0;
                LastDenseIndex = dense;
                LastPixel = physicalPixel;
                LastViewRevision = revision;
                return dense;
            }
            finally { _reading = false; }
        }
        finally
        {
            _clickWaiters--;
            if (_requested is not null && !_reading && !_closing && _clickWaiters == 0) DrainRequests();
        }
    }

    private async Task<ushort> ReadOne(Vector2I pixel, ulong revision)
    {
        if (_surface?.DillenView is not { } view || _viewport is null || _camera is null || !IsInsideTree()) return 0;
        if (pixel.X < 0 || pixel.Y < 0 || pixel.X >= view.Viewport.X || pixel.Y >= view.Viewport.Y) return 0;
        _camera.Transform = view.CameraTransform;
        _camera.Fov = view.FieldOfViewDegrees;
        _camera.Near = view.Near;
        _camera.Far = view.Far;
        var crop = new Vector3(view.Viewport.Y, view.Viewport.X - 2*pixel.X - 1, 2*pixel.Y + 1 - view.Viewport.Y) / TargetSize;
        RenderingServer.GlobalShaderParameterSet("dillen_pick_crop", crop);
        SynchronizeMeshes(new Rect2(pixel.X - TargetSize/2, pixel.Y - TargetSize/2, TargetSize, TargetSize));
        _viewport.RenderTargetUpdateMode = SubViewport.UpdateMode.Once;
        await ToSignal(RenderingServer.Singleton, RenderingServer.SignalName.FramePostDraw);
        if (_closing || revision != _surface.DillenViewRevision) return 0;

        Rid target = RenderingServer.ViewportGetTexture(_viewport.GetViewportRid());
        var completion = new TaskCompletionSource<ushort>(TaskCreationOptions.RunContinuationsAsynchronously);
        CancellationToken token = _lifetime.Token;
        RenderingServer.CallOnRenderThread(Callable.From(() => ReadTarget(target, completion, token)));
        return await completion.Task.WaitAsync(TimeSpan.FromSeconds(10), token);
    }

    private static void ReadTarget(Rid target, TaskCompletionSource<ushort> completion, CancellationToken token)
    {
        if (token.IsCancellationRequested) return;
        try
        {
            RenderingDevice device = RenderingServer.GetRenderingDevice()
                ?? throw new InvalidOperationException("GPU identity picking requires a RenderingDevice.");
            Rid texture = RenderingServer.TextureGetRdTexture(target, false);
            if (!texture.IsValid) throw new InvalidOperationException("Identity viewport has no GPU texture.");
            using RDTextureFormat description = device.TextureGetFormat(texture);
            bool blueFirst = description.Format switch
            {
                RenderingDevice.DataFormat.R8G8B8A8Unorm or RenderingDevice.DataFormat.R8G8B8A8Srgb => false,
                RenderingDevice.DataFormat.B8G8R8A8Unorm or RenderingDevice.DataFormat.B8G8R8A8Srgb => true,
                _ => throw new InvalidOperationException("Unsupported identity target format: " + description.Format)
            };
            Error result = device.TextureGetDataAsync(texture, 0, Callable.From<byte[]>(bytes =>
            {
                if (token.IsCancellationRequested) return;
                if (bytes.Length != TargetSize * TargetSize * 4)
                {
                    completion.TrySetException(new InvalidOperationException("Unexpected identity readback size: " + bytes.Length));
                    return;
                }
                const int center = (TargetSize * TargetSize / 2) * 4;
                int low = bytes[center + (blueFirst ? 2 : 0)], high = bytes[center + 1];
                int check = bytes[center + (blueFirst ? 0 : 2)];
                if (check != ((low + 17 * high) & 255))
                    completion.TrySetException(new InvalidOperationException("Province identity checksum mismatch."));
                else
                    completion.TrySetResult((ushort)(low | (high << 8)));
            }));
            if (result != Error.Ok) throw new InvalidOperationException("Could not queue identity readback: " + result);
        }
        catch (Exception error) { completion.TrySetException(error); }
    }

    private void SynchronizeMeshes(Rect2 region)
    {
        if (_surface is null || _viewport is null) return;
        _next.Clear();
        foreach (MeshInstance3D original in _surface.DillenIdentityMeshes(region))
        {
            if (_active.Contains(original))
            {
                _next.Add(original);
                continue;
            }
            if (!_meshes.TryGetValue(original, out MeshInstance3D? instance))
            {
                ShaderMaterial? source = original.MaterialOverride as ShaderMaterial
                    ?? original.Mesh?.SurfaceGetMaterial(0) as ShaderMaterial;
                if (source?.Shader is null) throw new InvalidOperationException("Identity mesh has no shader.");
                instance = new MeshInstance3D
                {
                    Name = "IdentityMesh", Mesh = original.Mesh, Layers = 1,
                    Transform = original.GlobalTransform, MaterialOverride = IdentityMaterial(source),
                    CustomAabb = original.CustomAabb, CastShadow = GeometryInstance3D.ShadowCastingSetting.Off,
                };
                _meshes.Add(original, instance);
                _viewport.AddChild(instance);
            }
            else instance.Layers = 1;
            _next.Add(original);
        }
        foreach (var original in _active)
            if (!_next.Contains(original)) _meshes[original].Layers = 0;
        (_active, _next) = (_next, _active);
    }

    private ShaderMaterial IdentityMaterial(ShaderMaterial source)
    {
        if (_materials.TryGetValue(source,out ShaderMaterial? material)) return material;
        Shader shader = source.Shader!;
        if (!_shaders.TryGetValue(shader,out Shader? identityShader))
        {
            identityShader = new Shader { Code = IdentityCode(shader.Code) };
            _shaders.Add(shader,identityShader);
        }
        material = new ShaderMaterial { Shader = identityShader, RenderPriority = source.RenderPriority };
        foreach (Godot.Collections.Dictionary parameter in RenderingServer.GetShaderParameterList(shader.GetRid()))
        {
            string name = parameter["name"].AsString();
            Variant value = source.GetShaderParameter(name);
            if (value.VariantType != Variant.Type.Nil) material.SetShaderParameter(name,value);
        }
        material.SetShaderParameter("dillen_identity_raster",_indices ?? throw new InvalidOperationException("Identity raster is not loaded."));
        _materials.Add(source,material);
        return material;
    }

    private void OnMaterialChanged(ShaderMaterial source,string name,Variant value)
    {
        if (_materials.TryGetValue(source,out ShaderMaterial? material)) material.SetShaderParameter(name,value);
    }

    private static int FunctionEnd(string code, string signature)
    {
        int function = code.IndexOf(signature, StringComparison.Ordinal);
        int start = function < 0 ? -1 : code.IndexOf('{', function);
        if (start < 0) throw new InvalidOperationException("Missing identity shader entry: " + signature);
        int depth = 1;
        for (int index = start + 1; index < code.Length; index++)
        {
            if (code[index] == '{') depth++;
            if (code[index] == '}' && --depth == 0) return index;
        }
        throw new InvalidOperationException("Unbalanced identity shader entry: " + signature);
    }

    private static string IdentityCode(string original)
    {
        if (!original.Contains("dillen_map_uv",StringComparison.Ordinal))
            throw new InvalidOperationException("An identity surface does not use the Dillen placement adapter.");
        string code = Regex.Replace(original,@"render_mode\s+[^;]+;",
            "render_mode unshaded, cull_disabled, fog_disabled, depth_draw_opaque;");
        code = Regex.Replace(code,@"stencil_mode\s+[^;]+;","");
        // Keep the original fragment's clip/alpha-test decisions but make the
        // identity output opaque, so blending cannot invent another index.
        code = Regex.Replace(code,@"\bALPHA\s*=\s*[^;]+;","");
        code = code.Insert(FunctionEnd(code, "void vertex()"), """
    POSITION.xy = POSITION.xy * dillen_pick_crop.x
        + vec2(dillen_pick_crop.y, dillen_pick_crop.z * sign(PROJECTION_MATRIX[1][1])) * POSITION.w;

""");
        string output = """

    vec3 dillen_encoded = vec3(0.0);
    if (dillen_map_uv.y >= 0.0 && dillen_map_uv.y <= 1.0) {
        ivec2 dillen_size = textureSize(dillen_identity_raster,0);
        ivec2 dillen_texel = ivec2(floor(vec2(fract(dillen_map_uv.x),dillen_map_uv.y)*vec2(dillen_size)));
        dillen_texel = clamp(dillen_texel,ivec2(0),dillen_size-ivec2(1));
        dillen_encoded = texelFetch(dillen_identity_raster,dillen_texel,0).rgb;
    }
    ALBEDO = OUTPUT_IS_SRGB ? dillen_encoded : dillen_to_linear(dillen_encoded);
    EMISSION = vec3(0.0);
""";
        code = code.Insert(FunctionEnd(code, "void fragment()"), output);
        return code.Replace("shader_type spatial;", "shader_type spatial;\nglobal uniform vec3 dillen_pick_crop;\nuniform sampler2D dillen_identity_raster : filter_nearest, repeat_disable;", StringComparison.Ordinal);
    }

    public override void _ExitTree()
    {
        _closing = true;
        _lifetime.Cancel();
        _lifetime.Dispose();
        _active.Clear();
        _next.Clear();
        if (_surface is not null) _surface.DillenMaterialChanged -= OnMaterialChanged;
        foreach (ShaderMaterial material in _materials.Values) material.Dispose();
        foreach (Shader shader in _shaders.Values) shader.Dispose();
        _materials.Clear();
        _shaders.Clear();
        _meshes.Clear();
        _indices?.Dispose();
        _indices = null;
    }
}
