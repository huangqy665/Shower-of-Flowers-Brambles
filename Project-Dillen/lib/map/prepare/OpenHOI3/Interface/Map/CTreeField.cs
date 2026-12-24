using System;
using System.Collections.Generic;
using System.Linq;
using OpenHOI3.Sim;

namespace OpenHOI3.Interface.Map;

public sealed class CTreeField
{
	public const int TileSize = 50;
	public const uint Seed = 42;
	public const int TemplateTrees = 100;
	public const int VerticesPerTree = 16;

	public const int Stride = 5;

	private static readonly (float Height, float U0, float U1)[] Cards =
	{
		(0.5f, 0.375f, 0.5f), (0.375f, 0.25f, 0.375f), (0.225f, 0.125f, 0.25f), (0.05f, 0f, 0.125f),
	};

	private const float Reach = 1.2f;

	private const float OnLand = 0.02f;

	public static readonly int[] Triangles =
		{ 0, 1, 2, 2, 3, 0, 4, 5, 6, 6, 7, 4, 8, 9, 10, 10, 11, 8, 12, 13, 14, 14, 15, 12 };

	private readonly float[] _template;

	private CTreeField(IReadOnlyList<CTreePoint>[] tiles, int columns, float[] template)
	{
		Tiles = tiles;
		Columns = columns;
		_template = template;
	}

	public IReadOnlyList<CTreePoint>[] Tiles { get; }

	public int Columns { get; }

	public int Count => Tiles.Sum(tile => tile.Count);

	public static CTreeField Build(byte[] terrain, int width, int height, Func<int, int, int> province, Func<int, bool> isSea,
		IReadOnlyList<int> typeOfIndex, IReadOnlyList<int> rowOfIndex, IReadOnlyList<float> densities)
	{
		var random = new CRandom(Seed);
		int columns = width / TileSize + 1;
		int rows = height / TileSize + 1;
		var tiles = new IReadOnlyList<CTreePoint>[columns * rows];
		var walked = new List<CTreePoint>();
		for (int tileIndex = 0; tileIndex < tiles.Length; tileIndex++)
		{
			walked.Clear();
			int x0 = tileIndex % columns * TileSize, y0 = tileIndex / columns * TileSize;
			for (int north = y0; north < Math.Min(y0 + TileSize, height); north++)
			{
				for (int east = x0; east < Math.Min(x0 + TileSize, width); east++)
				{
					int id = province(east, north);
					if (id <= 0)
					{
						continue;
					}
					int index = terrain[north * width + east];
					int type = typeOfIndex[index];
					int treeRow = rowOfIndex[index];
					if (type < 0 || treeRow <= 0)
					{
						continue;
					}
					if (densities[type] >= Draw(random))
					{
						walked.Add(new CTreePoint(east, north, id, type, 4 - treeRow, !isSea(id)));
					}
				}
			}
			tiles[tileIndex] = Order(walked);
		}
		return new CTreeField(tiles, columns, Template(random));
	}

	private static float Draw(CRandom random) => (float)(random.Next() & 0x7FFFFFFF) * (1f / 2147483648f);

	private static CTreePoint[] Order(List<CTreePoint> walked)
	{
		var firstOf = new Dictionary<int, int>();
		foreach (CTreePoint point in walked)
		{
			firstOf.TryAdd(point.Province, firstOf.Count);
		}
		return walked.Select((point, at) => (point, at))
			.OrderBy(entry => entry.point.Type).ThenBy(entry => firstOf[entry.point.Province]).ThenBy(entry => entry.at)
			.Select(entry => entry.point).ToArray();
	}

	private static float[] Template(CRandom random)
	{
		var template = new float[TemplateTrees * VerticesPerTree * Stride];
		int at = 0;
		for (int tree = 0; tree < TemplateTrees; tree++)
		{
			float angle = (float)(Draw(random) * 2.0 * 3.1415927410125732);
			float cosine = (float)Math.Cos(angle), sine = (float)Math.Sin(angle);
			foreach ((float height, float u0, float u1) in Cards)
			{
				foreach ((float east, float depth, float textureColumn, float textureRow) in new[]
				{
					(Reach * sine, -Reach * cosine, u1, 0f), (-Reach * cosine, -Reach * sine, u0, 0f),
					(-Reach * sine, Reach * cosine, u0, 0.25f), (Reach * cosine, Reach * sine, u1, 0.25f),
				})
				{
					template[at++] = east;
					template[at++] = height;
					template[at++] = depth;
					template[at++] = textureColumn;
					template[at++] = textureRow;
				}
			}
		}
		return template;
	}

	public List<float> Vertices(int tile, int type, Func<int, bool>? snowed)
	{
		return Vertices(tile, type, snowed, 0, Tiles[tile].Count);
	}

	internal List<float> Vertices(int tile, int type, Func<int, bool>? snowed, int first, int end)
	{
		var vertices = new List<float>((end - first) * VerticesPerTree * Stride);
		IReadOnlyList<CTreePoint> points = Tiles[tile];
		for (int pointIndex = first; pointIndex < end; pointIndex++)
		{
			CTreePoint point = points[pointIndex];
			if (point.Type != type)
			{
				continue;
			}
			float lift = point.OnLand ? OnLand : 0f;
			float snow = snowed?.Invoke(point.Province) == true ? 0.5f : 0f;
			int from = pointIndex % TemplateTrees * VerticesPerTree * Stride;
			for (int vertex = 0; vertex < VerticesPerTree; vertex++)
			{
				int at = from + vertex * Stride;
				vertices.Add(_template[at] + point.X);
				vertices.Add(_template[at + 1] + lift);
				vertices.Add(_template[at + 2] + point.Y);
				vertices.Add(_template[at + 3] + snow);
				vertices.Add(_template[at + 4] + 0.25f * point.Kind);
			}
		}
		return vertices;
	}

	public ReadOnlySpan<float> TemplateTree(int tree) =>
		_template.AsSpan(tree * VerticesPerTree * Stride, VerticesPerTree * Stride);
}
