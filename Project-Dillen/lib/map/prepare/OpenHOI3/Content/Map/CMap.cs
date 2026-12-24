using System;
using System.Collections.Generic;
using System.Globalization;
using OpenHOI3.Content.Clausewitz;
using OpenHOI3.Sim.Provinces;

namespace OpenHOI3.Content.Map;

/// <summary>
/// The map as geography: which province every point belongs to, and which provinces
/// touch. None of it changes during a game, which is why it is not part of the game
/// state. The rules are in <c>docs/mechanics/map.md</c>.
///
/// <b>y counts north.</b> Row 0 of the raster is the far south, as it is in the
/// original, so a coordinate from <c>positions.txt</c> indexes it directly. Anything
/// that draws the map top-down has to flip it, and <see cref="DisplayRow"/> exists so
/// that nobody does that arithmetic twice.
/// </summary>
public sealed partial class CMap
{
	private const string DefinitionFile = "map/default.map";

	private readonly ushort[] _raster;
	private readonly bool[] _isSea;

	private CMap(int width, int height, ushort[] raster, bool[] isSea,
		CProvinceShape[] shapes, int[][] neighbours, CExplicitAdjacency[] explicitAdjacencies,
		CTerrain[] terrains, CTerrain?[] terrain, string[] continents, List<string> continentNames,
		CMapPositions positions, CProvinceEdge[][] edges, List<CRegion> regions, string[] sourceFiles)
	{
		ContinentNames = continentNames;
		Regions = regions;
		Width = width;
		Height = height;
		_raster = raster;
		_isSea = isSea;
		Shapes = shapes;
		Neighbours = neighbours;
		ExplicitAdjacencies = explicitAdjacencies;
		Terrains = terrains;
		Terrain = terrain;
		Continents = continents;
		Positions = positions.Unit;
		var labels = new CMapPosition[shapes.Length];
		for (int id = 0; id < shapes.Length; id++)
		{
			labels[id] = shapes[id].IsEmpty ? default : new CMapPosition(shapes[id].CentreX, shapes[id].CentreY);
		}
		LabelPositions = labels;
		TextPositions = positions.Text;
		ProvinceLabels = positions.Labels;
		NavalBasePositions = positions.NavalBase;
		BuildingPositions = positions.Buildings;
		CityPositions = positions.City;
		Edges = edges;
		SourceFiles = sourceFiles;

		CMapPorts.Result ports = CMapPorts.Build(isSea.Length, IsSea, ProvinceAt, edges, positions.Ports, continents);
		PortSea = ports.PortSea;
		SeaIndex = ports.SeaIndex;
		SeaIndexCount = ports.Count;
	}

	public int Width { get; }

	public int Height { get; }

	/// <summary>One more than the highest province id, because id 0 is an entry too.</summary>
	public int ProvinceCount => _isSea.Length;

	/// <summary>Per province id. An id with no pixel has an empty shape.</summary>
	public IReadOnlyList<CProvinceShape> Shapes { get; }

	/// <summary>Per province id, the ids it touches, ascending.</summary>
	public IReadOnlyList<int[]> Neighbours { get; }

	public IReadOnlyList<CExplicitAdjacency> ExplicitAdjacencies { get; }

	/// <summary>The terrain categories, in the order the definition file declares them.</summary>
	public IReadOnlyList<CTerrain> Terrains { get; }

	/// <summary>
	/// Per province id, the terrain the map gives it - the one painted most around
	/// where its name is written - or null where nothing known is painted. A province's
	/// history file may say otherwise.
	/// </summary>
	public IReadOnlyList<CTerrain?> Terrain { get; }

	/// <summary>
	/// Per province id, the ways out of it: to which neighbour, of what kind, and how
	/// far. In the original's order, which is the order a route is searched in.
	/// </summary>
	public IReadOnlyList<CProvinceEdge[]> Edges { get; }

	/// <summary>
	/// Per province id, the name of the continent it is on, or an empty string for a
	/// province no continent lists - every sea province, for one.
	/// </summary>
	public IReadOnlyList<string> Continents { get; }

	/// <summary>The continents' names, in the file's order.</summary>
	public IReadOnlyList<string> ContinentNames { get; }

	/// <summary>The regions of <c>region.txt</c>, in the file's order.</summary>
	public IReadOnlyList<CRegion> Regions { get; }

	/// <summary>
	/// The regions <c>coastlines.txt</c> names, as indices into <see cref="Regions"/> in their order: the coasts along
	/// which naval bases let two countries share a strategic resource (<c>docs/mechanics/modifiers.md</c>, section 6).
	/// </summary>
	public IReadOnlyList<int> CoastlineRegions { get; init; } = Array.Empty<int>();

	/// <summary>
	/// Per province id, the one point that stands for it: where a unit there is drawn.
	/// The centre of its bounding box unless <c>positions.txt</c> says otherwise.
	/// </summary>
	public IReadOnlyList<CMapPosition> Positions { get; }

	/// <summary>
	/// Per province id, the centre of its bounding box, which nothing in <c>positions.txt</c> moves: where the original stands
	/// a building's picture and a resource icon whose building the file gives the province no point for.
	/// </summary>
	public IReadOnlyList<CMapPosition> LabelPositions { get; }

	/// <summary>
	/// Per province id, where its name is written: <c>text_position</c>, or two map pixels
	/// south of the centre of its bounding box. Its terrain is taken around this point.
	/// </summary>
	public IReadOnlyList<CMapPosition> TextPositions { get; }

	/// <summary>Per province id, where and how its name is written on the near map, as positions.txt gives it.</summary>
	public IReadOnlyList<CProvinceLabel> ProvinceLabels { get; }

	/// <summary>
	/// Per province id, where its port is drawn: <c>naval_base</c>, or the centre of its
	/// bounding box. The land end of a distance between land and sea.
	/// </summary>
	public IReadOnlyList<CMapPosition> NavalBasePositions { get; }

	/// <summary>
	/// Per province id, where <c>positions.txt</c> puts each kind of building, in the
	/// file's order. A building the file does not place is not in the list.
	/// </summary>
	public IReadOnlyList<CBuildingPosition[]> BuildingPositions { get; }

	/// <summary>
	/// Per province id, its city: <c>city</c> as <c>positions.txt</c> writes it, not cut, or the centre of its bounding box.
	/// The one thing that stands there is the capital marker (<c>docs/mechanics/mapunits.md</c>, section 9). Empty where
	/// the map was made without the positions file's reader.
	/// </summary>
	public IReadOnlyList<CMapPoint> CityPositions { get; }

	/// <summary>
	/// Per province id, the sea province its port opens onto, or 0 for a province with
	/// no port: see <see cref="CMapPorts"/>.
	/// </summary>
	public IReadOnlyList<int> PortSea { get; }

	/// <summary>
	/// Per province id, its number in the table of distances by sea, or -1: every port
	/// has one and every sea province that is not a lake.
	/// </summary>
	public IReadOnlyList<int> SeaIndex { get; }

	/// <summary>How many provinces have a number in the table of distances by sea.</summary>
	public int SeaIndexCount { get; }

	/// <summary>Every file this was built from, for whatever needs to know when one changes.</summary>
	public IReadOnlyList<string> SourceFiles { get; }

	/// <summary>The id raster, <c>[y * Width + x]</c> with y counting north.</summary>
	public ReadOnlySpan<ushort> Raster => _raster;

	public bool IsSea(int provinceId)
	{
		return provinceId > 0 && provinceId < _isSea.Length && _isSea[provinceId];
	}

	/// <summary>
	/// The province at a point, or 0. x wraps, because the map is a cylinder; y does
	/// not, and a point above or below the map belongs to nothing.
	/// </summary>
	public int ProvinceAt(int pointX, int pointY)
	{
		if (pointY < 0 || pointY >= Height)
		{
			return 0;
		}
		int wrapped = ((pointX % Width) + Width) % Width;
		return _raster[pointY * Width + wrapped];
	}

	/// <summary>The row a north-counting y falls on when the map is drawn with north at the top.</summary>
	public int DisplayRow(int pointY)
	{
		return Height - 1 - pointY;
	}

	/// <summary>The terrain bitmap read, 8 bits and the map's size, which the map's surface plants its trees from; null for none.</summary>
	public string? TerrainFile { get; private init; }

	/// <summary>map/trees.txt's tree types, in the file's order.</summary>
	public IReadOnlyList<CTreeType> TreeTypes { get; private init; } = Array.Empty<CTreeType>();

	/// <summary>For each terrain palette index, the tree type its terrain.txt entry names, or -1.</summary>
	public IReadOnlyList<int> TreeTypeOfIndex { get; private init; } = Array.Empty<int>();

	/// <summary>For each terrain palette index, d of <see cref="CTerrainReader.Definition.TreeRowOfIndex"/>.</summary>
	public IReadOnlyList<int> TreeRowOfIndex { get; private init; } = Array.Empty<int>();

	/// <summary>The river bitmap read, 8 bits and the map's size, which the map's surface traces its rivers from; null for none.</summary>
	public string? RiversFile { get; private init; }

	/// <summary>A list of camera heights of default.map, in the file's order; none where it has no such list.</summary>
	private static float[] ReadHeights(ClausewitzNode definition, string key)
	{
		if (definition.Get(key) is not { } list)
		{
			return Array.Empty<float>();
		}
		var heights = new List<float>();
		foreach (ClausewitzNode entry in list.Children)
		{
			if (float.TryParse(entry.Value ?? entry.Key, NumberStyles.Float, CultureInfo.InvariantCulture, out float height))
			{
				heights.Add(height);
			}
		}
		return heights.ToArray();
	}

	/// <summary>What terrain.txt says of each palette index, which the map cache's builder reads.</summary>
	public CTerrainReader.Definition TerrainDefinition { get; private init; }

	/// <summary>
	/// <c>terrain_sheet_heights</c>: the camera heights above which the map is drawn the next way - its far view, a height
	/// strictly above the first in TFH's 500 [mod: map/default.map] (<c>reversing/findings/FINDINGS-farmap.md</c>, A.1).
	/// </summary>
	public IReadOnlyList<float> TerrainSheetHeights { get; private init; } = Array.Empty<float>();

	/// <summary><c>border_heights</c>: the heights at which the land borders take their next texture (150 and 500 in TFH).</summary>
	public IReadOnlyList<float> BorderHeights { get; private init; } = Array.Empty<float>();

	/// <summary><c>border_cutoff</c>: the height from which no land border is drawn (500.0 in TFH).</summary>
	public float BorderCutoff { get; private init; }

	/// <summary>
	/// Which pixels terrain.bmp paints with a category that is water, x a column and y counted from the south; null where
	/// the map has no terrain. The sea zones' borders are drawn on these (<c>docs/mechanics/mapdraw.md</c>, section 4).
	/// </summary>
	public System.Collections.BitArray? WaterPixels { get; private init; }

	/// <summary>Whether a pixel is painted water; false off the map or where there is no terrain.</summary>
	public bool IsWaterPixel(int pointX, int pointY)
	{
		return WaterPixels is { } water && pointX >= 0 && pointY >= 0 && pointX < Width && pointY < Height && water[pointY * Width + pointX];
	}

	private static System.Collections.BitArray? WaterMask(CBitmapFile? terrain, CTerrainReader.Definition definition, int width, int height)
	{
		if (terrain is null || definition.Categories is null)
		{
			return null;
		}
		var water = new System.Collections.BitArray(width * height);
		for (int pointY = 0; pointY < height; pointY++)
		{
			for (int pointX = 0; pointX < width; pointX++)
			{
				int category = CTerrainReader.CategoryAt(terrain, definition, pointX, pointY);
				water[pointY * width + pointX] = category >= 0 && definition.Categories[category].IsWater;
			}
		}
		return water;
	}

	/// <summary>
	/// The map's level at a camera height, as the original counts it for the land: one more than the last of
	/// <see cref="TerrainSheetHeights"/> the height is strictly above, nought for none - above nought the far view.
	/// </summary>
	public int Level(float height)
	{
		int level = 0;
		for (int itemIndex = 0; itemIndex < TerrainSheetHeights.Count; itemIndex++)
		{
			if (height > TerrainSheetHeights[itemIndex])
			{
				level = itemIndex + 1;
			}
		}
		return level;
	}

	/// <summary>
	/// Per province id, the palette index of <c>climate.bmp</c> under its unit point - one pixel, the index and not its
	/// colour - which is the whole of where its temperature starts (<c>docs/mechanics/weather.md</c>, section 1). Nought
	/// where the file is missing or the point is off the map.
	/// </summary>
	public IReadOnlyList<byte> ClimateIndex { get; private init; } = Array.Empty<byte>();

	private static CProvinceShape[] MeasureShapes(ushort[] raster, int width, int height, int provinceCount)
	{
		var minX = new int[provinceCount];
		var minY = new int[provinceCount];
		var maxX = new int[provinceCount];
		var maxY = new int[provinceCount];
		var count = new int[provinceCount];
		Array.Fill(minX, int.MaxValue);
		Array.Fill(minY, int.MaxValue);
		Array.Fill(maxX, int.MinValue);
		Array.Fill(maxY, int.MinValue);

		for (int pointY = 0; pointY < height; pointY++)
		{
			ReadOnlySpan<ushort> row = raster.AsSpan(pointY * width, width);
			for (int pointX = 0; pointX < width; pointX++)
			{
				int id = row[pointX];
				if (id >= provinceCount)
				{
					continue;
				}
				count[id]++;
				if (pointX < minX[id]) { minX[id] = pointX; }
				if (pointX > maxX[id]) { maxX[id] = pointX; }
				if (pointY < minY[id]) { minY[id] = pointY; }
				if (pointY > maxY[id]) { maxY[id] = pointY; }
			}
		}

		var shapes = new CProvinceShape[provinceCount];
		for (int id = 0; id < provinceCount; id++)
		{
			shapes[id] = count[id] == 0
				? default
				: new CProvinceShape(minX[id], minY[id], maxX[id], maxY[id], count[id]);
		}
		return shapes;
	}

	/// <summary>
	/// Two provinces touch when two of their pixels sit side by side or one above the
	/// other; diagonals do not count. The last column is beside the first, because the
	/// map is a cylinder - the one part of this the original has not been read for.
	/// </summary>
	private static List<HashSet<int>> FindRasterAdjacency(ushort[] raster, int width, int height,
		int provinceCount)
	{
		var touching = new List<HashSet<int>>(provinceCount);
		for (int id = 0; id < provinceCount; id++)
		{
			touching.Add(new HashSet<int>());
		}

		// A border is many pixels long, so the same pair comes up again and again.
		int lastA = 0;
		int lastB = 0;
		void Touch(int firstProvince, int secondProvince)
		{
			if (firstProvince == secondProvince || firstProvince == 0 || secondProvince == 0 || (firstProvince == lastA && secondProvince == lastB))
			{
				return;
			}
			lastA = firstProvince;
			lastB = secondProvince;
			touching[firstProvince].Add(secondProvince);
			touching[secondProvince].Add(firstProvince);
		}

		for (int pointY = 0; pointY < height; pointY++)
		{
			int rowStart = pointY * width;
			for (int pointX = 0; pointX < width; pointX++)
			{
				int here = raster[rowStart + pointX];
				Touch(here, raster[rowStart + (pointX + 1 == width ? 0 : pointX + 1)]);
				if (pointY + 1 < height)
				{
					Touch(here, raster[rowStart + width + pointX]);
				}
			}
		}
		return touching;
	}
}
