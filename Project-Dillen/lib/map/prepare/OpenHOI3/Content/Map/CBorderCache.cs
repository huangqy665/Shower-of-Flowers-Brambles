using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace OpenHOI3.Content.Map;

/// <summary>
/// The land borders' corner cache, read from the install's map cache as the original builds it once as the map is made
/// (<c>docs/mechanics/mapdraw.md</c>, section 4; <c>reversing/findings/FINDINGS-mapdraw.md</c>, B.7): each province's
/// junction pixels from <c>border_adj.bin</c>, and for each of them and its four neighbours the four bytes
/// <c>border_bitmap.bin</c> holds there and the byte of <c>map.bin</c>'s raster. Pixels are x a column and y counted from the
/// south; both rasters are a pixel wider and higher than the map, row y at y × (width + 1).
/// </summary>
public sealed class CBorderCache
{
	public const string PairsFile = "border_adj.bin";
	public const string BitmapFile = "border_bitmap.bin";
	public const string MapFile = CMapBin.File;

	/// <summary>The map cache's head: its tag, a word and two numbers [exe].</summary>
	private const int MapHead = CMapBin.Head;

	private readonly Dictionary<long, CBorderCorner> _corners = new();

	private CBorderCache(IReadOnlyList<(int X, int Y)>[] pairs, List<CBorderCorner> sorted)
	{
		Pairs = pairs;
		Corners = sorted;
		foreach (CBorderCorner corner in sorted)
		{
			_corners[Key(corner.X, corner.Y)] = corner;
		}
		foreach (CBorderCorner corner in sorted)
		{
			corner.Left = At(corner.X - 1, corner.Y);
			corner.Right = At(corner.X + 1, corner.Y);
			corner.Up = At(corner.X, corner.Y + 1);
			corner.Down = At(corner.X, corner.Y - 1);
		}
	}

	/// <summary>Each province's junction pixels in the file's order, by its id.</summary>
	public IReadOnlyList<(int X, int Y)>[] Pairs { get; }

	/// <summary>
	/// The sea zones' border quads of each tile of 50 by 50 pixels, by the tile's index (row × columns + column), in the
	/// order the original visits them, x outer and y inner (<c>FINDINGS-mapdraw.md</c>, B.8); empty where the map has no
	/// terrain to tell water by.
	/// </summary>
	public IReadOnlyList<CWaterBorderQuad>[] WaterBorders { get; private init; } = Array.Empty<IReadOnlyList<CWaterBorderQuad>>();

	/// <summary>
	/// Every water pixel with a province or a diagonal code in the bitmap, from x 2 to the width less one and y 2 to the
	/// height less one [exe], gathered by tile.
	/// </summary>
	private static IReadOnlyList<CWaterBorderQuad>[] GatherWaterBorders(byte[] bitmap, int width, int height, int columns,
		Func<int, int, bool> isWater)
	{
		const int Tile = CQuadTile.Size;
		int rows = (height + Tile - 1) / Tile;
		var tiles = new IReadOnlyList<CWaterBorderQuad>[columns * rows];
		int stride = width + 1;
		for (int row = 0; row < rows; row++)
		{
			for (int column = 0; column < columns; column++)
			{
				var quads = new List<CWaterBorderQuad>();
				for (int pointX = column * Tile; pointX < column * Tile + Tile; pointX++)
				{
					for (int pointY = row * Tile; pointY < row * Tile + Tile; pointY++)
					{
						if (pointX < 2 || pointY < 2 || pointX > width - 1 || pointY > height - 1 || !isWater(pointX, pointY))
						{
							continue;
						}
						long at = ((long)pointY * stride + pointX) * 4;
						byte province = bitmap[at], diagonal = bitmap[at + 3];
						if (province != 0 || diagonal != 0)
						{
							quads.Add(new CWaterBorderQuad((short)pointX, (short)pointY, province, diagonal));
						}
					}
				}
				tiles[row * columns + column] = quads;
			}
		}
		return tiles;
	}

	/// <summary>Every entry, by rows from the south and then from the west, which is the order the passes go in.</summary>
	public IReadOnlyList<CBorderCorner> Corners { get; }

	/// <summary>The entry at a pixel, or null.</summary>
	public CBorderCorner? At(int pointX, int pointY) => _corners.GetValueOrDefault(Key(pointX, pointY));

	private static long Key(int pointX, int pointY) => (long)pointY << 32 | (uint)pointX;

	/// <summary>
	/// A cache as this one stands, whose corners may be worked out again without touching this one's: every entry copied
	/// with its bytes and linked to its copied neighbours, the junction lists and the water borders - which nothing changes -
	/// shared. What a map view takes for a game, in place of reading the three files again.
	/// </summary>
	public CBorderCache Copy()
	{
		var copied = new List<CBorderCorner>(Corners.Count);
		foreach (CBorderCorner corner in Corners)
		{
			copied.Add(new CBorderCorner
			{
				X = corner.X,
				Y = corner.Y,
				Province = corner.Province,
				Shade = corner.Shade,
				Country = corner.Country,
				Diagonal = corner.Diagonal,
				Active = corner.Active,
				Cut = corner.Cut,
			});
		}
		return new CBorderCache(Pairs, copied) { WaterBorders = WaterBorders };
	}

	/// <summary>The cache, or null where the install has not the three files or they do not fit the map.</summary>
	public static CBorderCache? Load(CMapCache cache, int width, int height, Action<string> problem,
		Func<int, int, bool>? isWater = null)
	{
		string? pairsPath = cache.Find(PairsFile);
		string? bitmapPath = cache.Find(BitmapFile);
		string? mapPath = cache.Find(MapFile);
		if (pairsPath is null || bitmapPath is null || mapPath is null)
		{
			problem($"borders: no {PairsFile}, {BitmapFile} and {MapFile}; the borders' junctions are not drawn");
			return null;
		}
		return Read(File.ReadAllBytes(pairsPath), File.ReadAllBytes(bitmapPath), File.ReadAllBytes(mapPath), width, height, isWater,
			problem);
	}

	internal static CBorderCache Prepare(CMapCache cache, CMap map, string folder, Action<string> status)
	{
		string path = Path.Combine(folder, "corners.bin");
		var prepared = CPreparedFile.Read(path, reader =>
		{
			var pairs = new IReadOnlyList<(int X, int Y)>[reader.ReadInt32()];
			for (int index = 0; index < pairs.Length; index++) pairs[index] = reader.ReadArray<(int, int)>();
			int count = reader.ReadInt32();
			var corners = new List<CBorderCorner>(count);
			for (int index = 0; index < count; index++)
				corners.Add(new CBorderCorner
				{
					X = reader.ReadInt32(), Y = reader.ReadInt32(), Province = reader.ReadByte(),
					Shade = reader.ReadByte(), Country = reader.ReadByte(), Diagonal = reader.ReadByte(),
					Active = reader.ReadBoolean(), Cut = reader.ReadByte()
				});
			var water = new IReadOnlyList<CWaterBorderQuad>[reader.ReadInt32()];
			for (int index = 0; index < water.Length; index++) water[index] = reader.ReadArray<CWaterBorderQuad>();
			return new CBorderCache(pairs, corners) { WaterBorders = water };
		}, status);
		if (prepared != null) return prepared;

		var loaded = Load(cache, map.Width, map.Height, status, map.IsWaterPixel)
			?? throw new InvalidDataException("The generated map border cache could not be loaded.");
		CPreparedFile.Write(path, writer =>
		{
			writer.Write(loaded.Pairs.Length);
			foreach (var pair in loaded.Pairs) writer.WriteArray(pair.ToArray());
			writer.Write(loaded.Corners.Count);
			foreach (var corner in loaded.Corners)
			{
				writer.Write(corner.X);
				writer.Write(corner.Y);
				writer.Write(corner.Province);
				writer.Write(corner.Shade);
				writer.Write(corner.Country);
				writer.Write(corner.Diagonal);
				writer.Write(corner.Active);
				writer.Write(corner.Cut);
			}
			writer.Write(loaded.WaterBorders.Length);
			foreach (var tile in loaded.WaterBorders) writer.WriteArray(tile.ToArray());
		}, status);
		return loaded;
	}

	public static CBorderCache? Read(byte[] pairsFile, byte[] bitmap, byte[] map, int width, int height,
		Func<int, int, bool>? isWater, Action<string> problem)
	{
		int stride = width + 1;
		long pixels = (long)stride * (height + 1);
		if (bitmap.Length != pixels * 4)
		{
			problem($"borders: {BitmapFile} holds {bitmap.Length} bytes where the map wants {pixels * 4}");
			return null;
		}
		int mapRaster = map.Length >= MapHead + 4 ? MapHead + 4 + 8 * BitConverter.ToInt32(map, MapHead) : -1;
		if (mapRaster < 0 || map.Length - mapRaster != pixels)
		{
			problem($"borders: {MapFile}'s raster does not fit the map");
			return null;
		}

		// border_adj.bin: a count, then for each province a count and its pixels (x, y) [exe].
		var reader = new BinaryReader(new MemoryStream(pairsFile));
		int provinces = reader.ReadInt32();
		var pairs = new IReadOnlyList<(int X, int Y)>[provinces];
		for (int id = 0; id < provinces; id++)
		{
			int count = reader.ReadInt32();
			var list = new (int X, int Y)[count];
			for (int partIndex = 0; partIndex < count; partIndex++)
			{
				list[partIndex] = (reader.ReadInt32(), reader.ReadInt32());
			}
			pairs[id] = list;
		}
		if (reader.BaseStream.Position != pairsFile.Length)
		{
			problem($"borders: {PairsFile} does not read to its end");
		}

		// Each junction pixel an active entry, and its four neighbours where absent and inside the bitmap [exe].
		var corners = new Dictionary<long, CBorderCorner>();
		CBorderCorner Make(int pointX, int pointY)
		{
			long at = (long)pointY * stride + pointX;
			return new CBorderCorner
			{
				X = pointX,
				Y = pointY,
				Province = bitmap[at * 4],
				Shade = bitmap[at * 4 + 1],
				Country = bitmap[at * 4 + 2],
				Diagonal = bitmap[at * 4 + 3],
				Cut = map[mapRaster + at],
			};
		}
		foreach (IReadOnlyList<(int X, int Y)> list in pairs)
		{
			foreach ((int pointX, int pointY) in list)
			{
				if (pointX < 0 || pointY < 0 || pointX > width || pointY > height)
				{
					continue;
				}
				CBorderCorner corner = Make(pointX, pointY);
				corner.Active = pointY >= 1 && pointY <= height - 1;
				corners[Key(pointX, pointY)] = corner;
				foreach ((int nx, int ny) in new[] { (pointX + 1, pointY), (pointX, pointY + 1), (pointX - 1, pointY), (pointX, pointY - 1) })
				{
					if (nx >= 0 && ny >= 0 && nx <= width && ny <= height && !corners.ContainsKey(Key(nx, ny)))
					{
						corners[Key(nx, ny)] = Make(nx, ny);
					}
				}
			}
		}
		var sorted = new List<CBorderCorner>(corners.Values);
		sorted.Sort((first, second) => first.Y != second.Y ? first.Y.CompareTo(second.Y) : first.X.CompareTo(second.X));
		return new CBorderCache(pairs, sorted)
		{
			WaterBorders = isWater is null ? Array.Empty<IReadOnlyList<CWaterBorderQuad>>()
				: GatherWaterBorders(bitmap, width, height, width / CQuadTile.Size + 1, isWater),
		};
	}
}
