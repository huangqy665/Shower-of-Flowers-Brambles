using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Dillen.Rendering;
using OpenHOI3.Content;
using OpenHOI3.Content.Shaders;

namespace OpenHOI3.Gfx;

internal sealed record CEffectRequest(string File, string Technique, IReadOnlyDictionary<string, string> Device,
    IReadOnlyDictionary<string, string>? Shared = null, int Pass = 0, int Layer = 0, bool Identity = false,
    bool Optional = false, bool Overlay = false, EShaderTarget Target = EShaderTarget.Spatial, string? Drawn = null)
{
    internal CSpatialShaderAdapter? Adapter => Target != EShaderTarget.Spatial ? null :
        DillenMapShaderAdapter.For(File, Technique, Identity, Overlay);
    internal CEffectKey Key => CEffectKey.Create(File, Technique, Target, Drawn, Pass, Device, Shared, Layer, Overlay);
}

internal readonly record struct CEffectKey(string File, string Technique, EShaderTarget Target, string? Drawn,
    int Pass, string Device, string Shared, int Layer, bool Overlay)
{
    internal static CEffectKey Create(string file, string technique, EShaderTarget target, string? drawn, int pass,
        IReadOnlyDictionary<string, string>? device, IReadOnlyDictionary<string, string>? shared, int layer, bool overlay)
    {
        static string States(IReadOnlyDictionary<string, string>? values) => values is null ? "" :
            string.Join(";", values.OrderBy(pair => pair.Key, StringComparer.Ordinal).Select(pair => pair.Key + "=" + pair.Value));
        return new(file, technique, target, drawn, pass, States(device), States(shared), layer, overlay);
    }
}

internal sealed class CPreparedEffects
{
    internal sealed record Program(CPreparedShader Translation);
    internal IReadOnlyDictionary<CEffectKey, Program> Programs { get; }

    private CPreparedEffects(Dictionary<CEffectKey, Program> programs)
    {
        Programs = programs;
    }

    internal CPreparedShader Spatial(string file, string technique, IReadOnlyDictionary<string, string> device,
        IReadOnlyDictionary<string, string>? shared = null) =>
        Programs[CEffectKey.Create(file, technique, EShaderTarget.Spatial, null, 0, device, shared, 0, false)].Translation;

    internal static CPreparedEffects Prepare(CDirectorySettings directories, string folder,
        IEnumerable<CEffectRequest> requests, Action<string> status) => Prepare(directories, requests, status);

    internal static CPreparedEffects Prepare(CDirectorySettings directories,
        IEnumerable<CEffectRequest> requests, Action<string> status)
    {
        var programs = new Dictionary<CEffectKey, Program>();
        foreach (var group in requests.DistinctBy(request => request.Key).GroupBy(request => request.File))
        {
            string file = group.Key;
            var effect = CFxEffectReader.Read(directories, file);
            if (effect is null)
            {
                if (!group.All(request => request.Optional))
                    throw new FileNotFoundException("Missing required map effect: gfx/FX/" + file);
                status($"Optional map effect not installed: {file}");
                continue;
            }
            if (effect.Problems.Count != 0)
                throw new InvalidDataException($"Cannot parse gfx/FX/{file}: {string.Join("; ", effect.Problems)}");
            foreach (var request in group)
                programs.Add(request.Key, Translate(effect, request));
        }
        var polar = DillenMapShaderAdapter.Polar();
        programs.Add(CEffectKey.Create("dillen", polar.Technique, EShaderTarget.Spatial, null, 0, null, null, 0, false),
            new Program(polar));
        status($"DILLEN_FX_PREPARED variants={programs.Count}");
        return new CPreparedEffects(programs);
    }

    internal void Write(BinaryWriter writer)
    {
        var code = Programs.Values.Select(program => (program.Translation.Vertex, program.Translation.Fragment))
            .Distinct().ToArray();
        var ids = new Dictionary<(string Vertex, string Fragment), int>();
        writer.Write(code.Length);
        foreach (var source in code)
        {
            ids.Add(source, ids.Count);
            writer.Write(source.Vertex);
            writer.Write(source.Fragment);
        }
        writer.Write(Programs.Count);
        foreach (var (key, program) in Programs)
        {
            var shader = program.Translation;
            writer.Write(key.File);
            writer.Write(key.Technique);
            writer.Write(key.Pass);
            writer.Write(key.Layer);
            writer.Write(ids[(shader.Vertex, shader.Fragment)]);
            writer.Write(shader.Uniforms.Count);
            foreach (var uniform in shader.Uniforms)
            {
                writer.Write(uniform.FxName);
                writer.Write(uniform.Name);
            }
            writer.Write(shader.Textures.Count);
            foreach (var texture in shader.Textures)
            {
                writer.Write(texture.FxSampler);
                writer.Write(texture.Name);
                writer.Write(texture.Texture ?? "");
                writer.Write(texture.File ?? "");
                writer.Write(texture.Filter);
                writer.Write(texture.Repeat);
            }
            writer.Write(shader.States.Count);
            foreach (var state in shader.States)
            {
                writer.Write(state.Index is { } index ? $"{state.Name}[{index}]" : state.Name);
                writer.Write(state.Value);
            }
            writer.Write(shader.Inputs.Count);
            foreach (var input in shader.Inputs)
            {
                writer.Write(input.Semantic);
                writer.Write(input.Channel);
                writer.Write(input.Components);
            }
        }
    }

    private static Program Translate(CFxEffect effect, CEffectRequest request)
    {
        var technique = effect.Technique(request.Technique);
        string label = $"gfx/FX/{request.File} / {request.Technique} pass {request.Pass}";
        if (technique == null || request.Pass < 0 || request.Pass >= technique.Passes.Count)
            throw new InvalidDataException("Missing map effect technique or pass: " + label);
        var shader = CPreparedShaderWriter.Write(effect, technique, technique.Passes[request.Pass], request.Target,
            request.Drawn, request.Device, request.Shared, request.Adapter);
        if (shader.Problems.Count != 0)
            throw new InvalidDataException($"Cannot translate {label}: {string.Join("; ", shader.Problems)}");
        return new Program(shader);
    }
}
