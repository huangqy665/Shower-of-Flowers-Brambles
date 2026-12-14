using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using OpenHOI3.Content.Clausewitz;
using OpenHOI3.Sim;
using OpenHOI3.Sim.Provinces;

namespace OpenHOI3.Content.Map;

public sealed partial class CMap
{
	/// <summary>
	/// Builds OpenHOI3's geography view from Dillen's authoritative dense identity raster.
	/// Input rows count from the north; the one conversion here supplies the original renderer's south-first storage.
	/// No definition.csv or provinces.bmp is loaded and no province identifier is renumbered.
	/// Terrain/rivers are material inputs; their bitmap indices remain the original graphics pack's indices.
	/// </summary>
	public static CMap FromDillen(int width, int height, ushort[] topDownRaster, bool[] seaByDense,
		string terrainBitmapPath, CTerrainReader.Definition terrainDefinition, string? riverBitmapPath = null,
		CDirectorySettings? graphics = null, Action<string>? problem = null)
	{
		problem ??= CDiagnostics.Problem;
		if (width < 1 || height < 1 || topDownRaster.Length != checked(width * height))
			throw new ArgumentException("Dillen map dimensions do not match its dense identity raster");
		if (seaByDense.Length < 2 || seaByDense.Length > ushort.MaxValue || seaByDense[0])
			throw new ArgumentException("Dillen province table must reserve zero and fit the 16-bit dense identity contract");
		if (terrainDefinition.Categories is null || terrainDefinition.CategoryOfIndex is not { Length: 256 }
			|| terrainDefinition.PaletteSize <= 0)
			throw new ArgumentException("A complete graphics-pack terrain definition is required");
		var raster = new ushort[topDownRaster.Length];
		for (int row = 0; row < height; row++)
		{
			Array.Copy(topDownRaster, row * width, raster, (height - 1 - row) * width, width);
		}
		if (raster.Any(id => id >= seaByDense.Length))
			throw new ArgumentException("A dense province index is outside the Dillen identity table");
		var isSea = (bool[])seaByDense.Clone();
		CBitmapFile terrainBitmap = MaterialBitmap(terrainBitmapPath, width, height);
		CBitmapFile? rivers = riverBitmapPath is null ? null : MaterialBitmap(riverBitmapPath, width, height);
		CProvinceShape[] shapes = MeasureShapes(raster, width, height, isSea.Length);
		List<HashSet<int>> touching = FindRasterAdjacency(raster, width, height, isSea.Length);
		var neighbours = new int[isSea.Length][];
		var edges = new CProvinceEdge[isSea.Length][];
		var units = new CMapPosition[isSea.Length];
		var texts = new CMapPosition[isSea.Length];
		var buildings = new CBuildingPosition[isSea.Length][];
		var cities = new CMapPoint[isSea.Length];
		var labels = new CProvinceLabel[isSea.Length];
		for (int id = 0; id < isSea.Length; id++)
		{
			neighbours[id] = touching[id].OrderBy(to => to).ToArray();
			edges[id] = neighbours[id].Select(to => new CProvinceEdge(to, EProvinceEdgeKind.Plain, 0, CFixedPoint.Zero)).ToArray();
			int x = shapes[id].IsEmpty ? 0 : shapes[id].CentreX;
			int y = shapes[id].IsEmpty ? 0 : shapes[id].CentreY;
			units[id] = new CMapPosition(x, y);
			texts[id] = new CMapPosition(x, y - (int)CProvinceLabel.FallbackSouth);
			cities[id] = new CMapPoint(x, y);
			labels[id] = new CProvinceLabel(x, texts[id].Y, false, 0, 1);
			buildings[id] = Array.Empty<CBuildingPosition>();
		}
		var positions = new CMapPositions(units, texts, (CMapPosition[])units.Clone(), buildings, Array.Empty<CPortPlacement>())
		{
			Labels = labels,
			City = cities,
		};
		// The original's special source province number must not become a rule for a Dillen dense index.
		var terrain = CTerrainReader.FindTerrain(terrainBitmap, raster, terrainDefinition, positions, id => isSea[id], provinceTakenAtText: -1);
		var continents = Enumerable.Repeat(string.Empty, isSea.Length).ToArray();
		ClausewitzNode definition = graphics is not null && File.Exists(graphics.Resolve(DefinitionFile))
			? ClausewitzParser.ParseFile(graphics.Resolve(DefinitionFile)) : new ClausewitzNode();
		List<CTreeType> trees = graphics is null ? new List<CTreeType>()
			: CTreeReader.Read(graphics.Resolve("map/" + definition.GetString("tree_definition", "trees.txt")), problem);
		var treeTypes = Enumerable.Repeat(-1, 256).ToArray();
		for (int index = 0; index < treeTypes.Length; index++)
			if (terrainDefinition.TreeOfIndex?[index] is { } name)
				treeTypes[index] = trees.FindIndex(tree => tree.Name == name);
		float[] terrainHeights = ReadHeights(definition, "terrain_sheet_heights");
		float[] borderHeights = ReadHeights(definition, "border_heights");
		return new CMap(width, height, raster, isSea, shapes, neighbours, Array.Empty<CExplicitAdjacency>(),
			terrainDefinition.Categories, terrain, continents, new List<string>(), positions, edges,
			new List<CRegion>(), riverBitmapPath is null ? new[] { terrainBitmapPath } : new[] { terrainBitmapPath, riverBitmapPath })
		{
			TerrainFile = terrainBitmapPath,
			RiversFile = rivers is null ? null : riverBitmapPath,
			TerrainDefinition = terrainDefinition,
			WaterPixels = WaterMask(terrainBitmap, terrainDefinition, width, height),
			TreeTypes = trees,
			TreeTypeOfIndex = treeTypes,
			TreeRowOfIndex = terrainDefinition.TreeRowOfIndex ?? new int[256],
			TerrainSheetHeights = terrainHeights.Length == 0 ? new[] { 500f } : terrainHeights,
			BorderHeights = borderHeights.Length == 0 ? new[] { 150f, 500f } : borderHeights,
			BorderCutoff = definition.GetFloat("border_cutoff", 500f),
			ClimateIndex = new byte[isSea.Length],
		};
	}

	private static CBitmapFile MaterialBitmap(string path, int width, int height)
	{
		CBitmapFile bitmap = CBitmapFile.Read(path);
		if (bitmap.BitsPerPixel != 8 || bitmap.Width != width || bitmap.Height != height)
			throw new InvalidDataException($"'{path}' must be an 8-bit {width} x {height} material raster");
		return bitmap;
	}
}
