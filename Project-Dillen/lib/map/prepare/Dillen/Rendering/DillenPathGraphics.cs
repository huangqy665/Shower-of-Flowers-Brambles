using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using OpenHOI3.Content.BattlePlans;
using OpenHOI3.Content.Clausewitz;
using OpenHOI3.Content;
using OpenHOI3.Content.Map;
using OpenHOI3.Content.Shaders;
using OpenHOI3.Gfx;
using OpenHOI3.Map;

namespace Dillen.Rendering;

internal static class DillenPathGraphics
{
    private const string BandTechnique = "tec0";
    private static readonly string[] Pictures =
        { CArrowTypes.Move, CArrowTypes.Attack, CArrowTypes.Retreat, CArrowTypes.Strategic };

    private static readonly Dictionary<string, string> BillboardStates = new()
    {
        ["ALPHABLENDENABLE"] = "1", ["SRCBLEND"] = "SRCALPHA", ["DESTBLEND"] = "INVSRCALPHA"
    };

    internal sealed record Prepared(string HierarchyEffect, CBillboardType? Pointer, string PointerEffect, string BandEffect,
        string[] Bands, string[] OverlayTextures)
    {
        internal void Write(BinaryWriter writer)
        {
            writer.Write(HierarchyEffect);
            writer.Write(CMapSurface.HierarchyTechnique);
            writer.Write(CMapSurface.HierarchyPicture);
            writer.Write(PointerEffect);
            writer.Write(CBillboardTypes.PlainTechnique);
            writer.Write(Pointer?.TextureFile ?? "");
            writer.Write(Pointer?.Frames ?? 0);
            writer.Write(Pointer?.Scale ?? 0f);
            writer.Write(Pointer?.Offset ?? 0f);
            writer.Write(BandEffect);
            writer.Write(BandTechnique);
            writer.Write(Bands.Length);
            foreach (string band in Bands) writer.Write(band);
        }

        internal IEnumerable<CEffectRequest> Requests(IReadOnlyDictionary<string,string> states)
        {
            if (PointerEffect.Length > 0)
                yield return new(PointerEffect, CBillboardTypes.PlainTechnique, BillboardStates,
                    Target: EShaderTarget.Canvas, Drawn: "tex0");
            if (BandEffect.Length > 0) yield return new(BandEffect, BandTechnique, states, Overlay: true);
        }
    }

    internal static Prepared Prepare(CDirectorySettings directories, string folder, Action<string> status)
    {
        var declarations = InterfaceDirectories(directories);
        var files = declarations.ListFiles("interface", "*.gfx")
            .Select(path => (Path: path, Bytes: File.ReadAllBytes(path))).ToArray();
        string hierarchy = File.Exists(directories.Resolve(CFxEffectReader.Folder + "/" + CMapSurface.HierarchyFile))
            ? CMapSurface.HierarchyFile : "";
        var key = CPreparedFile.Key(new
        {
            Hierarchy = hierarchy,
            Files = files.Select(file => new { file.Path, Digest = Convert.ToHexString(SHA256.HashData(file.Bytes)) })
        });
        string cache = Path.Combine(folder, $"interface-{key}.bin");
        var prepared = CPreparedFile.Read(cache, reader => JsonSerializer.Deserialize<Prepared>(reader.BaseStream), status);
        if (prepared != null) return prepared;
        var billboards = new CBillboardTypes();
        var arrows = new CArrowTypes();
        var plans = new CPlanObjectTypes();
        var projections = new CProjectionTypes();
        foreach (var (file, bytes) in files)
        {
            ClausewitzNode root;
            try { root = ClausewitzParser.Parse(Encoding.Latin1.GetString(bytes), file); }
            catch (Exception error) when (error is IOException or FormatException or InvalidOperationException)
            {
                status($"Could not parse {file}: {error.Message}");
                continue;
            }
            billboards.ReadFile(root, file, status);
            arrows.ReadFile(root, file, status);
            projections.ReadFile(root, file, status);
            plans.Read(root);
        }
        var pointer = billboards.Find(CBillboardTypes.CounterArrow);
        string pointerEffect = pointer == null ? "" : EffectName(billboards.EffectFileOf(CBillboardTypes.PlainEffect));
        var bands = Pictures.Select(name => arrows.Find(name)?.BodyTextureFile ?? "").ToArray();
        var textures = plans.Arrows.SelectMany(arrow => new[] { arrow.Body, arrow.Head })
            .Concat(plans.Icons.Select(icon => icon.Texture))
            .Concat(projections.All.Select(projection => projection.TextureFile))
            .Concat(bands).Append(pointer?.TextureFile ?? "")
            .Where(name => name.Length > 0).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        var result = new Prepared(hierarchy, pointer, pointerEffect, EffectName(arrows.EffectFile), bands, textures);
        CPreparedFile.Write(cache, writer => JsonSerializer.Serialize(writer.BaseStream, result), status);
        return result;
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
}
