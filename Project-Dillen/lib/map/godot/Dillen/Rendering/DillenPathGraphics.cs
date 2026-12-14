using System;
using System.Collections.Generic;
using System.IO;
using Godot;
using OpenHOI3.Content;
using OpenHOI3.Content.Map;
using OpenHOI3.Content.Shaders;
using OpenHOI3.Gfx;
using OpenHOI3.Gui;

namespace Dillen.Rendering;

internal sealed class DillenPathGraphics : IDisposable
{
    private static readonly string[] Pictures =
        { CArrowTypes.Move, CArrowTypes.Attack, CArrowTypes.Retreat, CArrowTypes.Strategic };

    private static readonly Dictionary<string, string> BillboardStates = new()
    {
        ["ALPHABLENDENABLE"] = "1", ["SRCBLEND"] = "SRCALPHA", ["DESTBLEND"] = "INVSRCALPHA"
    };

    private readonly Texture2D?[] _textures = new Texture2D?[Pictures.Length];
    public Texture2D? Pointer { get; }
    public Rect2 PointerFrame { get; }
    public float PointerScale { get; }
    public float PointerOffset { get; }
    public ShaderMaterial? PointerMaterial { get; }
    public Shader? BandShader { get; }
    public CGodotShader?[] Translations { get; } = new CGodotShader?[1];

    public DillenPathGraphics(CDirectorySettings directories, CGuiContext gui,
        IReadOnlyDictionary<string, string> overlayStates)
    {
        var declarations = InterfaceDirectories(directories);
        var effects = new CEffectShaders(directories)
        {
            SpatialAdapter = DillenMapShaderAdapter.Adapter with { ForceDepthTest = false }
        };
        var billboards = CBillboardTypes.Load(declarations);
        if (billboards.Find(CBillboardTypes.CounterArrow) is { Scale: > 0f, Frames: > 0 } pointer &&
            Load(gui, pointer.TextureFile) is { } texture)
        {
            Pointer = texture;
            PointerFrame = new Rect2(0f, 0f, texture.GetWidth() / (float)pointer.Frames, texture.GetHeight());
            PointerScale = pointer.Scale;
            PointerOffset = pointer.Offset;
            PointerMaterial = Billboard(effects, billboards);
        }

        var arrows = CArrowTypes.Load(declarations);
        string file = EffectName(arrows.EffectFile);
        if (file.Length == 0) return;
        var band = effects.Get(file, "tec0", EShaderTarget.Spatial, device: overlayStates);
        if (band.Shader is null || band.Translation is null || band.Translation.Problems.Count != 0) return;
        BandShader = band.Shader;
        Translations[0] = band.Translation;
        for (int index = 0; index < Pictures.Length; index++)
            if (arrows.Find(Pictures[index]) is { } arrow)
                _textures[index] = Load(gui, arrow.BodyTextureFile);
    }

    private static CDirectorySettings InterfaceDirectories(CDirectorySettings directories)
    {
        if (Directory.Exists(directories.Resolve("interface"))) return directories;
        string? assets = Directory.GetParent(directories.Resolve("gfx/mapitems"))?.Parent?.FullName;
        return assets is not null && Directory.Exists(Path.Combine(assets, "interface"))
            ? CDirectorySettings.At(assets, directories.Mods, directories.DocumentsFolder)
            : directories;
    }

    private static string EffectName(string path) => Path.GetFileName(path.Replace('\\', '/'));

    private static Texture2D? Load(CGuiContext gui, string file) =>
        file.Length != 0 && gui.Textures.Exists(file) ? gui.Textures.LoadFromGamePath(file) : null;

    private static ShaderMaterial? Billboard(CEffectShaders effects, CBillboardTypes types)
    {
        string file = EffectName(types.EffectFileOf(CBillboardTypes.PlainEffect));
        if (file.Length == 0) return null;
        var effect = effects.Get(file, CBillboardTypes.PlainTechnique, EShaderTarget.Canvas, "tex0", device: BillboardStates);
        if (effect.Shader is null || effect.Translation is null || effect.Translation.Problems.Count != 0) return null;
        var material = new ShaderMaterial { Shader = effect.Shader };
        foreach (var uniform in effect.Translation.Uniforms)
        {
            if (uniform.Shared) continue;
            if (uniform.FxName is "vMultiplier" or "vScale" or "vFlip")
                material.SetShaderParameter(uniform.Name, 1f);
            else if (uniform.FxName == "vXOffset")
                material.SetShaderParameter(uniform.Name, 0f);
        }
        return material;
    }

    public Texture2D? Picture(int type) =>
        (type >= 0 && type < _textures.Length ? _textures[type] : null) ?? _textures[0];

    public void Dispose()
    {
        PointerMaterial?.Dispose();
        BandShader?.Dispose();
    }
}
