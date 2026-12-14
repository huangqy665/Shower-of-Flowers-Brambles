using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Dillen.Map.Interop;
using Godot;
using OpenHOI3.Content;
using OpenHOI3.Content.Clausewitz;
using OpenHOI3.Content.Map;
using OpenHOI3.Gfx;
using OpenHOI3.Gui;

namespace Dillen.Map.Host;

/// <summary>Adapts Dillen's declared assets to the original OpenHOI3 material inputs.</summary>
public sealed class MapResources
{
    public sealed record Resource(uint Index, string Name, string Kind, string Path, uint BufferKind,
        int Width, int Height, int GridColumns, int GridRows, int NativeWidth, int NativeHeight,
        string Digest, JsonElement Metadata);
    public sealed record Mode(string Id, string Label);

    public required CDirectorySettings Directories { get; init; }
    public required CMap Map { get; init; }
    public required CMapCache Cache { get; init; }
    public required IReadOnlyList<CQuadTile> Tiles { get; init; }
    public required CBorderCache Corners { get; init; }
    public required ushort[] Raster { get; init; }
    public required uint[] SourceIds { get; init; }
    public required Resource[] Assets { get; init; }
    public required Mode[] Modes { get; init; }
    public required Dictionary<string, string> Profile { get; init; }
    public required string CacheDirectory { get; init; }

    private static int Int(JsonElement value, string name) => value.TryGetProperty(name, out var item) && item.TryGetInt32(out int n) ? n : 0;
    private static string Text(JsonElement value, string name) => value.TryGetProperty(name, out var item) && item.ValueKind == JsonValueKind.String ? item.GetString()! : "";

    // Called on the content-loading worker, before any Godot resources exist.
    public static MapResources Load(NativeMap native, string graphicsRoot, string cacheRoot, Action<string> status)
    {
        var info = native.GetInfo();
        if (info.WorldSelected == 0) throw new InvalidOperationException("Select a Dillen world before binding the map renderer.");
        using JsonDocument metadata = native.Metadata();
        JsonElement root = metadata.RootElement;
        if (Int(root, "schema") != 1) throw new InvalidDataException("Unsupported map metadata version.");
        var assets = root.GetProperty("resources").EnumerateArray().Select(e => new Resource(
            checked((uint)Int(e, "index")), Text(e, "name"), Text(e, "kind"), Text(e, "path"), checked((uint)Int(e, "buffer_kind")),
            Int(e, "width"), Int(e, "height"), Int(e, "grid_columns"), Int(e, "grid_rows"), Int(e, "native_width"), Int(e, "native_height"),
            Text(e, "asset_digest"), e.Clone())).ToArray();
        var modes = root.GetProperty("modes").EnumerateArray().Select(e => new Mode(Text(e, "id"), Text(e, "label"))).ToArray();
        var profile = root.GetProperty("map").GetProperty("profile").EnumerateObject()
            .ToDictionary(e => e.Name, e => e.Value.GetString() ?? "", StringComparer.Ordinal);
        var (directories, nativeLayout) = GraphicsDirectories(graphicsRoot, Text(root, "content_root"),
            profile.GetValueOrDefault("graphics_asset_root", ""));
        foreach (string effect in new[] { "terrain_2_0.fx", "water.fx" })
        {
            string path = directories.Resolve("gfx/FX/" + effect);
            if (!File.Exists(path)) throw new FileNotFoundException($"Missing map effect gfx/FX/{effect}: {path}", path);
        }
        ClausewitzNode? mapDefinition = null;
        string defaultMap = directories.Resolve("map/default.map");
        if (File.Exists(defaultMap)) mapDefinition = ClausewitzParser.ParseFile(defaultMap);
        string terrainDefinitionPath = MapFile(directories, mapDefinition, "terrain_definition", "terrain.txt");
        if (!File.Exists(terrainDefinitionPath))
            throw new FileNotFoundException("The graphics resources require the terrain definition to interpret raw atlas indices: " + terrainDefinitionPath);
        bool northUpGraphics = GraphicsRastersAreNorthUp(profile, nativeLayout);
        status($"Map graphics: {directories.GameRoot}; BMP orientation: {(northUpGraphics ? "north_up" : "hoi3")}");
        CTerrainReader.Definition terrainDefinition = CTerrainReader.ReadDefinition(terrainDefinitionPath, status);
        ushort[] raster = native.ReadBuffer<ushort>(1);
        uint[] sourceIds = native.ReadBuffer<uint>(2);
        int width = checked((int)info.Width), height = checked((int)info.Height);
        if (raster.Length != checked(width * height) || sourceIds.Length != info.ProvinceCount + 1)
            throw new InvalidDataException("Dillen map dimensions and identity table disagree.");

        if (sourceIds.Length == 0 || sourceIds[0] != 0 || sourceIds.Skip(1).Any(id => id == 0)
            || sourceIds.Skip(1).Distinct().Count() != sourceIds.Length - 1)
            throw new InvalidDataException("Dillen's source province table must reserve zero and contain unique, nonzero source IDs.");
        bool[] sea = SeaIdentities(profile, mapDefinition, sourceIds, status);
        Resource[] rawTerrains = assets.Where(a => a.Kind == "map_terrain_raw").ToArray();
        if (rawTerrains.Length > 1)
            throw new InvalidDataException("More than one map_terrain_raw asset is declared; the renderer needs one terrain raster for this map.");
        Resource? rawTerrain = rawTerrains.SingleOrDefault();
        byte[] terrain;
        if (rawTerrain is not null)
        {
            if (rawTerrain.BufferKind != 10 || rawTerrain.Width != width || rawTerrain.Height != height)
                throw new InvalidDataException(rawTerrain.Name + " must be a byte raster matching the Dillen province dimensions.");
            terrain = ReadResource(native, rawTerrain);
        }
        else
        {
            string terrainFile = MapFile(directories, mapDefinition, "terrain", "terrain.bmp");
            status("No Dillen map_terrain_raw asset; using the declared graphics terrain bitmap: " + terrainFile);
            terrain = TopDownBitmap(terrainFile, width, height, northUpGraphics);
        }
        if (terrain.Length != raster.Length) throw new InvalidDataException("Raw terrain must have the same size as the Dillen province raster.");

        string riverPath = MapFile(directories, mapDefinition, "rivers", "rivers.bmp");
        byte[]? rivers = File.Exists(riverPath) ? TopDownBitmap(riverPath, width, height, northUpGraphics) : null;
        if (rivers is null && assets.Any(a => a.Kind == "map_river_width_raster"))
            throw new FileNotFoundException("River widths do not include sources and junctions. Supply the matching original-format river bitmap to preserve the OpenHOI3 tracing algorithm: " + riverPath);
        if (rivers is null && mapDefinition?.Get("rivers") is not null)
            throw new FileNotFoundException("Missing declared river bitmap: " + riverPath, riverPath);
        if (rivers is null) status("No river bitmap is declared or present; this map has no river geometry: " + riverPath);
        string trees = MapFile(directories, mapDefinition, "tree_definition", "trees.txt");
        if (!File.Exists(trees) && terrainDefinition.TreeOfIndex?.Any(name => !string.IsNullOrEmpty(name)) == true)
            throw new FileNotFoundException("The terrain definition references trees, but the tree definition is missing: " + trees);

        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        AppendHash(hash, "version", Encoding.UTF8.GetBytes("Dillen.OpenHOI3.MapCache.2"));
        Span<byte> dimensions = stackalloc byte[8];
        BinaryPrimitives.WriteInt32LittleEndian(dimensions, width);
        BinaryPrimitives.WriteInt32LittleEndian(dimensions[4..], height);
        AppendHash(hash, "dimensions", dimensions);
        AppendHash(hash, "provinces", MemoryMarshal.AsBytes(raster.AsSpan()));
        AppendHash(hash, "source_ids", MemoryMarshal.AsBytes(sourceIds.AsSpan()));
        AppendHash(hash, "terrain", terrain);
        AppendHash(hash, "sea", sea.Select(b => b ? (byte)1 : (byte)0).ToArray());
        AppendHash(hash, "terrain_definition", File.ReadAllBytes(terrainDefinitionPath));
        AppendHash(hash, "rivers", rivers ?? Array.Empty<byte>());
        AppendHash(hash, "map_definition", File.Exists(defaultMap) ? File.ReadAllBytes(defaultMap) : Array.Empty<byte>());
        AppendHash(hash, "tree_definition", File.Exists(trees) ? File.ReadAllBytes(trees) : Array.Empty<byte>());
        byte[] digest = hash.GetHashAndReset();
        string folder = Path.Combine(cacheRoot, Convert.ToHexString(digest).ToLowerInvariant());
        Directory.CreateDirectory(folder);
        string terrainBmp = Path.Combine(folder, "dillen_terrain.bmp");
        WriteOriginalBitmap(terrainBmp, width, height, terrain);
        string? riverBmp = null;
        if (rivers is not null)
        {
            riverBmp = Path.Combine(folder, "dillen_rivers.bmp");
            WriteOriginalBitmap(riverBmp, width, height, rivers);
        }
        status("Building map geometry");
        CMap map = CMap.FromDillen(width, height, raster, sea, terrainBmp, terrainDefinition, riverBmp, directories, status);
        if (terrainDefinition.TreeOfIndex is { } treeNames)
        {
            for (int index = 0; index < treeNames.Length; index++)
                if (treeNames[index] is { } name && map.TreeTypeOfIndex[index] < 0)
                    throw new InvalidDataException($"Terrain references tree '{name}' not defined in {trees}.");
        }
        foreach (var tree in map.TreeTypes) NormalizeTexturePath("map/" + tree.Texture);
        CMapCache cache = CMapCache.BuildForDillen(directories, folder, map, BinaryPrimitives.ReadUInt32LittleEndian(digest), status);
        IReadOnlyList<CQuadTile> tiles = CQuadCache.Load(cache, status);
        CBorderCache? corners = CBorderCache.Load(cache, width, height, status, map.IsWaterPixel);
        if (tiles.Count == 0 && sea.Skip(1).Any(isSea => !isSea)) throw new InvalidDataException("The map has no drawable land tiles.");
        if (corners is null) throw new InvalidDataException("The generated map border cache could not be loaded.");
        return new MapResources { Directories = directories, Map = map, Cache = cache, Tiles = tiles, Corners = corners,
            Raster = raster, SourceIds = sourceIds, Assets = assets, Modes = modes, Profile = profile, CacheDirectory = folder };
    }

    private static bool[] SeaIdentities(Dictionary<string, string> profile, ClausewitzNode? map, uint[] sourceIds, Action<string> status)
    {
        var ids = new HashSet<uint>();
        if (profile.TryGetValue("sea_source_ids", out string? explicitIds))
        {
            foreach (string word in explicitIds.Split(new[] { ',', ' ', ';', '\t', '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries))
                if (uint.TryParse(word, NumberStyles.None, CultureInfo.InvariantCulture, out uint id) && id != 0) ids.Add(id);
                else throw new InvalidDataException("desktop_map.sea_source_ids contains an invalid source province ID: " + word);
        }
        else if (map?.Get("sea_starts") is { } declared)
        {
            foreach (ClausewitzNode entry in declared.Children)
                if (uint.TryParse(entry.Value, NumberStyles.None, CultureInfo.InvariantCulture, out uint id) && id != 0) ids.Add(id);
                else throw new InvalidDataException("map/default.map contains an invalid sea province ID.");
        }
        else throw new InvalidDataException("Declare desktop_map.sea_source_ids, or provide map/default.map with sea_starts. Sea identities are never inferred from political colours.");
        var sources = sourceIds.Skip(1).ToHashSet();
        uint[] absent = ids.Where(id => !sources.Contains(id)).Order().ToArray();
        if (absent.Length > 0)
        {
            string summary = string.Join(", ", absent.Take(8)) + (absent.Length > 8 ? ", …" : "");
            if (profile.ContainsKey("sea_source_ids"))
                throw new InvalidDataException("desktop_map.sea_source_ids refers to source IDs absent from this Dillen map: " + summary);
            status($"map/default.map declares {absent.Length} sea IDs outside the selected Dillen map; only matching source IDs are used ({summary}).");
        }
        var sea = new bool[sourceIds.Length];
        for (int dense = 1; dense < sea.Length; dense++) sea[dense] = ids.Contains(sourceIds[dense]);
        return sea;
    }

    private static string MapFile(CDirectorySettings directories, ClausewitzNode? definition, string key, string fallback)
        => directories.Resolve(NormalizeTexturePath("map/" + (definition?.GetString(key, fallback) ?? fallback)));

    private static (CDirectorySettings Directories, bool NativeLayout) GraphicsDirectories(string graphicsRoot, string contentRoot, string assetRoot)
    {
        bool useContentRoot = string.IsNullOrWhiteSpace(graphicsRoot);
        if (useContentRoot && string.IsNullOrWhiteSpace(contentRoot))
            throw new InvalidDataException("Map metadata has no content_root. Specify --graphics-root.");
        string root = Path.GetFullPath(useContentRoot ? contentRoot : graphicsRoot);
        if (!Directory.Exists(root)) throw new DirectoryNotFoundException("Missing graphics root: " + root);
        string source = Path.Combine(root, "map", "source");
        bool hasSource = Directory.Exists(source);
        if (!useContentRoot || !hasSource)
        {
            var external = CDirectorySettings.At(root);
            if (Directory.Exists(external.Resolve("gfx/FX"))
                || (!hasSource && !File.Exists(Path.Combine(root, "default.map")) && !Directory.Exists(Path.Combine(root, "fx"))))
                return (external, false);
            if (!hasSource) source = root;
        }
        string effects = Path.Combine(source, "fx");
        if (Directory.Exists(effects) && !File.Exists(Path.Combine(effects, "terrain_2_0.fx")))
        {
            string[] candidates = Directory.EnumerateDirectories(effects)
                .Where(folder => File.Exists(Path.Combine(folder, "terrain_2_0.fx"))).ToArray();
            if (candidates.Length > 1)
                throw new InvalidDataException("Multiple map effect directories contain terrain_2_0.fx: " + string.Join(", ", candidates));
            if (candidates.Length == 1) effects = candidates[0];
        }
        if (Path.IsPathRooted(assetRoot) || assetRoot.Replace('\\','/').Split('/').Contains(".."))
            throw new InvalidDataException("graphics_asset_root must be a relative content directory");
        return (CDirectorySettings.AtMapSource(root, source, effects, Path.Combine(root, assetRoot)), true);
    }

    private static bool GraphicsRastersAreNorthUp(Dictionary<string, string> profile, bool nativeLayout)
    {
        string value = profile.GetValueOrDefault("graphics_raster_orientation", nativeLayout ? "north_up" : "hoi3");
        return value switch
        {
            "hoi3" => false,
            "north_up" => true,
            _ => throw new InvalidDataException("desktop_map.graphics_raster_orientation must be hoi3 or north_up.")
        };
    }

    private static byte[] TopDownBitmap(string path, int width, int height, bool northUpGraphics)
    {
        if (!File.Exists(path)) throw new FileNotFoundException("Missing map raster: " + path);
        CBitmapFile bitmap = CBitmapFile.Read(path);
        if (bitmap.Width != width || bitmap.Height != height || bitmap.BitsPerPixel != 8)
            throw new InvalidDataException(path + " must be an indexed 8-bit bitmap matching the Dillen map dimensions.");
        byte[] imageRows = bitmap.NorthRaster();
        return northUpGraphics ? imageRows : FlipRows(imageRows, width, height);
    }

    private static byte[] FlipRows(byte[] bytes, int width, int height)
    {
        var flipped = new byte[bytes.Length];
        for (int y = 0; y < height; y++) Array.Copy(bytes, y * width, flipped, (height - 1 - y) * width, width);
        return flipped;
    }

    private static void WriteOriginalBitmap(string path, int width, int height, byte[] northFirst)
    {
        // CDillenBitmap writes an ordinary BMP; original readers expect the image itself upside down.
        // Their NorthRaster() then matches CMap.FromDillen's one conversion to south-first coordinates.
        CDillenBitmap.Write(path, width, height, FlipRows(northFirst, width, height));
    }

    private static void AppendHash(IncrementalHash hash, string name, ReadOnlySpan<byte> bytes)
    {
        byte[] label = Encoding.UTF8.GetBytes(name);
        Span<byte> lengths = stackalloc byte[8];
        BinaryPrimitives.WriteInt32LittleEndian(lengths, label.Length);
        BinaryPrimitives.WriteInt32LittleEndian(lengths[4..], bytes.Length);
        hash.AppendData(lengths); hash.AppendData(label); hash.AppendData(bytes);
    }

    private static byte[] ReadResource(NativeMap native, Resource resource)
    {
        try { return native.ReadBuffer<byte>(resource.BufferKind, resource.Index); }
        finally { native.ReleaseResource(resource.Index); }
    }

    private static readonly Dictionary<string, string[]> TextureBindings = new(StringComparer.Ordinal)
    {
        ["map_detail_texture"] = new[] { "map/terrain/texturesheet.tga" },
        ["map_detail_alpha"] = new[] { "map/terrain/terrainalpha.tga" },
        ["map_colormap"] = new[] { "map/terrain/colormap_no_shadow.dds" },
        ["map_colormap_close"] = new[] { "map/terrain/colormap.dds" },
        ["map_colormap_near"] = new[] { "map/terrain/colormap.dds" },
        ["map_colormap_water"] = new[] { "map/terrain/colormap_water.dds" },
        ["map_base_texture"] = new[] { "map/terrain/base.dds" },
        ["map_sea_normal"] = new[] { "map/terrain/sea_normal.dds" },
        ["map_shimmer_noise"] = new[] { "map/terrain/noise-2d.dds" },
        ["map_grain_noise"] = new[] { "map/terrain/test_noise.dds" },
        ["map_water_blur"] = new[] { "map/terrain/water_blur_20_pixels_tilable.dds" },
        ["map_ocean_texture"] = new[] { "map/terrain/water.dds" },
        ["map_overlay_tile"] = new[] { "map/terrain/map_overlay_tile.dds" },
        ["map_political_relief"] = new[] { "map/terrain/colormap_political.dds" },
        ["map_border_atlas"] = new[] { "map/terrain/borders.tga" },
        ["map_river_body_texture"] = new[] { "map/terrain/river_body.tga" },
        ["map_river_movement_texture"] = new[] { "map/terrain/river_movement.tga" }
    };

    private sealed record TextureAssignment(Resource Resource, int Priority);

    private static string NormalizeTexturePath(string path)
    {
        path = path.Replace('\\', '/').Trim();
        string[] pieces = path.Split('/');
        if (path.Length == 0 || path.StartsWith('/') || path.Contains(':')
            || pieces.Any(piece => piece.Length == 0 || piece is "." or ".."))
            throw new InvalidDataException("Effect texture paths must be nonempty game-relative paths: " + path);
        return path;
    }

    private static Dictionary<string, TextureAssignment> SelectTextures(IEnumerable<Resource> assets)
    {
        var selected = new Dictionary<string, TextureAssignment>(StringComparer.OrdinalIgnoreCase);
        foreach (Resource resource in assets)
        {
            string[]? paths;
            int priority;
            if (resource.Metadata.GetProperty("properties").TryGetProperty("effect_texture_path", out var declaredPath))
            {
                if (declaredPath.ValueKind != JsonValueKind.String)
                    throw new InvalidDataException(resource.Name + ": effect_texture_path must be a game-relative string.");
                paths = new[] { NormalizeTexturePath(declaredPath.GetString() ?? "") };
                priority = 100;
            }
            else if (resource.Kind == "map_pattern_mask")
            {
                paths = new[] { "map/terrain/stripes.dds" };
                priority = 0;
            }
            else
            {
                if (!TextureBindings.TryGetValue(resource.Kind, out paths)) continue;
                // The emitter's close/near assets are two resolutions of colormap.dds, not additional FX slots.
                // Prefer native-resolution near tiles; keep colormap_no_shadow.dds a separate logical resource.
                priority = resource.Kind == "map_colormap_near" ? 20 : resource.Kind == "map_colormap_close" ? 10 : 0;
            }
            if (resource.BufferKind != 11 && !(resource.Kind == "map_pattern_mask" && resource.BufferKind == 12))
                throw new InvalidDataException(resource.Name + " cannot be bound as a texture: expected RGBA8 or a map_pattern_mask image payload.");
            foreach (string path in paths)
            {
                if (!selected.TryGetValue(path, out var previous) || priority > previous.Priority)
                    selected[path] = new TextureAssignment(resource, priority);
                else if (priority == previous.Priority && previous.Resource.Index != resource.Index)
                    throw new InvalidDataException($"Ambiguous texture binding '{path}': {previous.Resource.Name} and {resource.Name} have the same priority.");
            }
        }
        return selected;
    }

    // Godot Image/Texture objects must be created on the host's main thread.
    public CGuiContext CreateRenderingContext(NativeMap native)
    {
        var textures = new CTextureManager(Directories);
        foreach (var group in SelectTextures(Assets).GroupBy(pair => pair.Value.Resource.Index))
        {
            Resource resource = group.First().Value.Resource;
            byte[] bytes = ReadResource(native, resource);
            Texture2D texture;
            if (resource.BufferKind == 12)
            {
                using Image mask = CTextureManager.DecodeBuffer(bytes, resource.Path)
                    ?? throw new InvalidDataException(resource.Name + ": could not decode the Dillen pattern mask.");
                texture = ImageTexture.CreateFromImage(mask);
            }
            else
            {
                int width = resource.Width, height = resource.Height;
                if (resource.GridColumns > 0 || resource.GridRows > 0)
                {
                    bytes = UnpackTiles(resource, bytes);
                    width = resource.NativeWidth; height = resource.NativeHeight;
                }
                if (width <= 0 || height <= 0 || bytes.Length != checked(width * height * 4))
                    throw new InvalidDataException(resource.Name + " has invalid RGBA dimensions.");
                using Image image = Image.CreateFromData(width, height, false, Image.Format.Rgba8, bytes);
                string orientation = Text(resource.Metadata.GetProperty("properties"), "raster_orientation");
                if (orientation == "north_up") image.FlipY();
                else if (orientation != "" && orientation != "south_up")
                    throw new InvalidDataException(resource.Name + " has an invalid raster_orientation.");
                texture = ImageTexture.CreateFromImage(image);
            }
            foreach (var binding in group) textures.Register(binding.Key, texture);
        }
        return new CGuiContext { Effects = new CEffectShaders(Directories), Textures = textures };
    }

    private static byte[] UnpackTiles(Resource resource, byte[] layers)
    {
        int width = resource.NativeWidth, height = resource.NativeHeight;
        int tileWidth = resource.Width, tileHeight = resource.Height;
        if (width <= 0 || height <= 0 || tileWidth <= 0 || tileHeight <= 0 || resource.GridColumns <= 0 || resource.GridRows <= 0
            || resource.GridColumns != (width + tileWidth - 1) / tileWidth || resource.GridRows != (height + tileHeight - 1) / tileHeight
            || layers.Length != checked(resource.GridColumns * resource.GridRows * tileWidth * tileHeight * 4))
            throw new InvalidDataException(resource.Name + " has invalid texture-array geometry.");
        var image = new byte[checked(width * height * 4)];
        for (int row = 0; row < resource.GridRows; row++)
            for (int column = 0; column < resource.GridColumns; column++)
            {
                int x = column * tileWidth, y = row * tileHeight;
                int copyWidth = Math.Min(tileWidth, width - x), copyHeight = Math.Min(tileHeight, height - y);
                int layer = (row * resource.GridColumns + column) * tileWidth * tileHeight * 4;
                for (int scan = 0; scan < copyHeight; scan++)
                    Array.Copy(layers, layer + scan * tileWidth * 4, image, ((y + scan) * width + x) * 4, copyWidth * 4);
            }
        return image;
    }

    public static Image LookupImage(byte[] rgba)
    {
        if (rgba.Length > 256 * 256 * 4 || rgba.Length % 4 != 0) throw new InvalidDataException("Invalid province colour table.");
        var full = new byte[256 * 256 * 4];
        Array.Copy(rgba, full, rgba.Length);
        return Image.CreateFromData(256, 256, false, Image.Format.Rgba8, full);
    }
}
