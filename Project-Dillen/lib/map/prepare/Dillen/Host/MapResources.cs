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
using Dillen.Rendering;
using OpenHOI3.Map;
using OpenHOI3.Content.Textures;
using OpenHOI3.Content;
using OpenHOI3.Content.Clausewitz;
using OpenHOI3.Content.Map;
using OpenHOI3.Gfx;

namespace Dillen.Map.Host;

internal static class MapResources
{
    private sealed record Resource(int Index, string Name, string Kind, int BufferKind,
        int Width, int Height, int GridColumns, int GridRows, int NativeWidth, int NativeHeight,
        JsonElement Properties);

    private static int Int(JsonElement value, string name) =>
        value.TryGetProperty(name, out var item) ? item.GetInt32() : 0;

    private static string Text(JsonElement value, string name) =>
        value.TryGetProperty(name, out var item) && item.ValueKind == JsonValueKind.String ? item.GetString()! : "";

    private static int Dimension(JsonElement root, string name)
    {
        int value = root.GetProperty(name).GetInt32();
        if (value <= 0 || value != root.GetProperty("map").GetProperty(name).GetInt32())
            throw new InvalidDataException("Invalid or inconsistent map " + name);
        return value;
    }

    private static T[] ReadBuffer<T>(string path, int count) where T : unmanaged
    {
        using var stream = File.OpenRead(path);
        if (stream.Length != (long)count * System.Runtime.CompilerServices.Unsafe.SizeOf<T>())
            throw new InvalidDataException("Unexpected buffer length: " + path);
        var values = GC.AllocateUninitializedArray<T>(count);
        stream.ReadExactly(MemoryMarshal.AsBytes(values.AsSpan()));
        return values;
    }

    internal static void Write(BinaryWriter writer, string input, string graphicsRoot, string cacheRoot, Action<string> status)
    {
        using JsonDocument metadata = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(input, "metadata.json")));
        JsonElement root = metadata.RootElement;
        if (Int(root, "schema") != 1) throw new InvalidDataException("Unsupported map metadata version.");
        int width = Dimension(root, "width"), height = Dimension(root, "height");
        int provinceCount = Dimension(root, "province_count");
        if (provinceCount >= ushort.MaxValue) throw new InvalidDataException("Too many dense province IDs.");
        string? mapDigest = root.GetProperty("map_digest").GetString();
        if (string.IsNullOrWhiteSpace(mapDigest)) throw new InvalidDataException("Missing map digest.");
        var assets = root.GetProperty("resources").EnumerateArray().Select(entry => new Resource(
            entry.GetProperty("index").GetInt32(), Text(entry, "name"), Text(entry, "kind"),
            Int(entry, "buffer_kind"), Int(entry, "width"), Int(entry, "height"), Int(entry, "grid_columns"),
            Int(entry, "grid_rows"), Int(entry, "native_width"), Int(entry, "native_height"),
            entry.GetProperty("properties"))).ToArray();
        if (assets.Any(asset => asset.Index < 0) || assets.Select(asset => asset.Index).Distinct().Count() != assets.Length)
            throw new InvalidDataException("Invalid or duplicate resource index.");
        var profile = root.GetProperty("map").GetProperty("profile").EnumerateObject()
            .ToDictionary(entry => entry.Name, entry => entry.Value.GetString() ?? "", StringComparer.Ordinal);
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
        ushort[] raster = ReadBuffer<ushort>(Path.Combine(input, "1.bin"), checked(width * height));
        uint[] sourceIds = ReadBuffer<uint>(Path.Combine(input, "2.bin"), provinceCount + 1);
        if (sourceIds.Length == 0 || sourceIds[0] != 0 || sourceIds.Skip(1).Any(id => id == 0)
            || sourceIds.Skip(1).Distinct().Count() != sourceIds.Length - 1)
            throw new InvalidDataException("Dillen's source province table must reserve zero and contain unique, nonzero source IDs.");
        bool[] sea = SeaIdentities(profile, mapDefinition, sourceIds, status);
        Resource[] rawTerrains = assets.Where(asset => asset.Kind == "map_terrain_raw").ToArray();
        if (rawTerrains.Length > 1)
            throw new InvalidDataException("More than one map_terrain_raw asset is declared; the renderer needs one terrain raster for this map.");
        Resource? rawTerrain = rawTerrains.SingleOrDefault();
        byte[] terrain;
        if (rawTerrain is not null)
        {
            if (rawTerrain.BufferKind != 10 || rawTerrain.Width != width || rawTerrain.Height != height)
                throw new InvalidDataException(rawTerrain.Name + " must be a byte raster matching the Dillen province dimensions.");
            terrain = ReadBuffer<byte>(ResourcePath(input, rawTerrain), raster.Length);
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
        if (rivers is null && assets.Any(asset => asset.Kind == "map_river_width_raster"))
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
        AppendHash(hash, "sea", sea.Select(value => value ? (byte)1 : (byte)0).ToArray());
        AppendHash(hash, "terrain_definition", File.ReadAllBytes(terrainDefinitionPath));
        AppendHash(hash, "rivers", rivers ?? Array.Empty<byte>());
        AppendHash(hash, "map_definition", File.Exists(defaultMap) ? File.ReadAllBytes(defaultMap) : Array.Empty<byte>());
        AppendHash(hash, "tree_definition", File.Exists(trees) ? File.ReadAllBytes(trees) : Array.Empty<byte>());
        byte[] digest = hash.GetHashAndReset();
        status($"DILLEN_GRAPHICS map_digest={mapDigest} geography_sha256={Convert.ToHexString(digest)}");
        string folder = Path.Combine(cacheRoot, Convert.ToHexString(digest).ToLowerInvariant());
        Directory.CreateDirectory(folder);
        string terrainBmp = Path.Combine(folder, "dillen_terrain.bmp");
        string? riverBmp = rivers == null ? null : Path.Combine(folder, "dillen_rivers.bmp");
        string preparedRoot = CPreparedFile.Folder(cacheRoot);
        string preparedFolder = Path.Combine(preparedRoot, Convert.ToHexString(digest));
        status("Preparing map geography");
        uint stamp = BinaryPrimitives.ReadUInt32LittleEndian(digest);
        CMap map;
        CMapCache cache;
        using (var gate = new System.Threading.Mutex(false, "Dillen.Map." + Convert.ToHexString(digest)))
        {
            try { gate.WaitOne(); }
            catch (System.Threading.AbandonedMutexException) { status("Rechecking interrupted map cache construction."); }
            try
            {
                CMapCache? existing = CMapCache.TryOpenPrepared(directories, folder, stamp);
                if (existing == null)
                {
                    WriteOriginalBitmap(terrainBmp, width, height, terrain);
                    if (rivers != null) WriteOriginalBitmap(riverBmp!, width, height, rivers);
                }
                map = CMap.FromDillen(width, height, raster, sea, terrainBmp, terrainDefinition, riverBmp,
                    directories, status, mapDefinition ?? new ClausewitzNode(), preparedFolder);
                if (terrainDefinition.TreeOfIndex is { } treeNames)
                {
                    for (int index = 0; index < treeNames.Length; index++)
                        if (treeNames[index] is { } name && map.TreeTypeOfIndex[index] < 0)
                            throw new InvalidDataException($"Terrain references tree '{name}' not defined in {trees}.");
                }
                foreach (var tree in map.TreeTypes) NormalizeTexturePath("map/" + tree.Texture);
                cache = existing ?? CMapCache.BuildForDillen(directories, folder, map, stamp, status);
            }
            finally { gate.ReleaseMutex(); }
        }
        var corners = CBorderCache.Prepare(cache, map, preparedFolder, status);
        var paths = DillenPathGraphics.Prepare(directories, preparedRoot, status);
        var effects = CPreparedEffects.Prepare(directories, preparedRoot, CMapSurface.EffectRequests(map, corners, paths), status);
        var pictures = PrepareTextures(input, directories, assets, map, corners, paths, status);
        const string exitName = "map/terrain/river_exit.dds";
        CPreparedTexture? riverExit = map.RiversFile == null ? null : pictures[exitName]();
        var surface = CMapSurface.PrepareSurface(map, cache, corners, effects, riverExit?.Width ?? 0, preparedFolder, status);
        if (surface.Land.Count == 0 && sea.Skip(1).Any(isSea => !isSea)) throw new InvalidDataException("The map has no drawable land tiles.");
        foreach (var tile in surface.Land)
        {
            string name = CQuadCache.TextureFile(tile.Info.Index);
            string path = cache.Find(name) ?? throw new FileNotFoundException("Missing map tile picture: " + name);
            pictures.Add(name, () => CPreparedTexture.Read(path));
        }

        string patternMode = profile.GetValueOrDefault("pattern_ground_mode", "");
        if (!float.TryParse(profile.GetValueOrDefault("pattern_obscured_scale", "1"),
                NumberStyles.Float, CultureInfo.InvariantCulture, out float patternScale)
            || !float.IsFinite(patternScale) || patternScale < 0 || patternScale > 1)
            throw new InvalidDataException("Expected pattern_obscured_scale between zero and one.");
        writer.Write("DILGL005"u8);
        writer.Write(width);
        writer.Write(height);
        writer.WriteArray(sourceIds);
        writer.Write(root.TryGetProperty("polar_colour", out var polar) && polar.ValueKind != JsonValueKind.Null
            ? polar.GetUInt32() : uint.MaxValue);
        writer.Write(mapDigest);
        using (var anchors = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(input, "icon-anchors.json"))))
        {
            writer.Write(anchors.RootElement.EnumerateObject().Count());
            foreach (var group in anchors.RootElement.EnumerateObject())
            {
                writer.Write(group.Name);
                writer.Write(group.Value.GetArrayLength());
                foreach (var point in group.Value.EnumerateArray()) writer.Write(point[0].GetUInt32());
                writer.Write(checked(2 * group.Value.GetArrayLength()));
                foreach (var point in group.Value.EnumerateArray())
                {
                    writer.Write(point[1].GetDouble());
                    writer.Write(point[2].GetDouble());
                }
            }
        }
        writer.Write(pictures.Count);
        foreach (var (name, read) in pictures)
        {
            var picture = riverExit != null && name.Equals(exitName, StringComparison.OrdinalIgnoreCase) ? riverExit : read();
            writer.Write(name);
            writer.Write(picture.Width);
            writer.Write(picture.Height);
            writer.Write("RGBA8");
            writer.Write(picture.Bytes.Length);
            writer.Write(picture.Bytes);
            writer.Write(picture.MipCount);
        }
        effects.Write(writer);
        CMapSurface.Write(writer, surface, map, corners);
        writer.Write(patternMode);
        writer.Write(patternScale);
        paths.Write(writer);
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
        for (int rowOffset = 0; rowOffset < height; rowOffset++) Array.Copy(bytes, rowOffset * width, flipped, (height - 1 - rowOffset) * width, width);
        return flipped;
    }

    private static void WriteOriginalBitmap(string path, int width, int height, byte[] northFirst)
    {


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

    private static string ResourcePath(string input, Resource resource) =>
        Path.Combine(input, $"resource-{resource.Index}.bin");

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
            if (resource.Properties.TryGetProperty("effect_texture_path", out var declaredPath))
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

    private static CPreparedTexture ReadTexture(string input, Resource resource)
    {
        string path = ResourcePath(input, resource);
        if (resource.BufferKind == 12) return CPreparedTexture.Read(path);
        int width = resource.Width, height = resource.Height;
        byte[] bytes = File.ReadAllBytes(path);
        if (resource.GridColumns > 0 || resource.GridRows > 0)
        {
            bytes = UnpackTiles(resource, bytes);
            width = resource.NativeWidth;
            height = resource.NativeHeight;
        }
        if (width <= 0 || height <= 0 || bytes.Length != checked(width * height * 4))
            throw new InvalidDataException(resource.Name + " has invalid RGBA dimensions.");
        string orientation = Text(resource.Properties, "raster_orientation");
        if (orientation == "north_up") bytes = FlipRows(bytes, width * 4, height);
        else if (orientation != "" && orientation != "south_up")
            throw new InvalidDataException(resource.Name + " has an invalid raster_orientation.");
        return new CPreparedTexture(width, height, bytes);
    }

    private static Dictionary<string, Func<CPreparedTexture>> PrepareTextures(string input, CDirectorySettings directories,
        Resource[] assets, CMap map, CBorderCache corners, DillenPathGraphics.Prepared paths, Action<string> status)
    {
        var pictures = new Dictionary<string, Func<CPreparedTexture>>(StringComparer.OrdinalIgnoreCase);
        foreach (var (name, assignment) in SelectTextures(assets))
            pictures.Add(name, () => ReadTexture(input, assignment.Resource));

        void Include(string logical, bool required)
        {
            string key = logical.Replace('\\','/').TrimStart('/');
            if (pictures.ContainsKey(key)) return;
            if (directories.ResolveTexture(logical) is not { } path)
            {
                if (required) throw new FileNotFoundException("Missing map texture: " + logical);
                status("Optional map texture not installed: " + logical);
                return;
            }
            pictures.Add(key, () => CPreparedTexture.Read(path));
        }
        var textures = new HashSet<string>(new[] { "base.dds", "colormap.dds", "colormap_water.dds", "colormap_political.dds",
            "texturesheet.tga", "texturesheet2.tga", "map_overlay_tile.dds", "noise_test2.dds", "sea_normal.dds", "stripes.dds",
            "shore.tga", "shore_alpha.tga", "shore_alpha_outline.tga" },StringComparer.Ordinal);
        for (int border = 0; border <= map.BorderHeights.Count; border++)
            textures.Add(border == 0 ? "borders.tga" : $"borders{border+1}.tga");
        if (corners.WaterBorders.Any(tile => tile.Count != 0)) { textures.Add("water_borders.dds"); textures.Add("water_diag_borders.dds"); }
        if (map.RiversFile != null) { textures.Add("river_body.tga"); textures.Add("river_movement.tga"); textures.Add("river_exit.dds"); }
        foreach (string texture in textures) Include("map/terrain/" + texture, true);
        foreach (var tree in map.TreeTypes) Include("map/" + tree.Texture, true);
        foreach (string path in paths.OverlayTextures) Include(path, false);
        Include(CMapSurface.FrontPicture, false);
        Include(CMapSurface.HierarchyPicture, false);
        Include(CMapSurface.CirclePicture, false);
        return pictures;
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
                int columnOffset = column * tileWidth, rowOffset = row * tileHeight;
                int copyWidth = Math.Min(tileWidth, width - columnOffset), copyHeight = Math.Min(tileHeight, height - rowOffset);
                int layer = (row * resource.GridColumns + column) * tileWidth * tileHeight * 4;
                for (int scan = 0; scan < copyHeight; scan++)
                    Array.Copy(layers, layer + scan * tileWidth * 4, image, ((rowOffset + scan) * width + columnOffset) * 4, copyWidth * 4);
            }
        return image;
    }
}
