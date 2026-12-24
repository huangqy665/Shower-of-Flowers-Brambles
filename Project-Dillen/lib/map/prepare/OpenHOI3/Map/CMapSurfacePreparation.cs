using System;
using System.Collections.Generic;
using System.Collections.Frozen;
using System.IO;
using System.Linq;
using System.Numerics;
using OpenHOI3.Content.Map;
using OpenHOI3.Content.Shaders;
using OpenHOI3.Gfx;
using OpenHOI3.Interface.Map;

namespace OpenHOI3.Map;

public partial class CMapSurface
{
	internal readonly record struct TileExtent(float Left, float Bottom, float Right, float Top);

	internal static TileExtent Measure<T>(T[] positions, int stride,
		bool border = false) where T : INumber<T>
	{
		float left = float.MaxValue, right = float.MinValue, bottom = float.MaxValue, top = float.MinValue;
		for (int index = 0; index + 1 < positions.Length; index += stride)
		{
			float east = float.CreateTruncating(positions[index]);
			float north = float.CreateTruncating(positions[index + 1]);
			if (border)
			{
				east -= MathF.Sign(east) * 1000f;
				north -= MathF.Sign(north) * 1000f;
			}
			left = MathF.Min(left, east);
			right = MathF.Max(right, east);
			bottom = MathF.Min(bottom, north);
			top = MathF.Max(top, north);
		}
		return new TileExtent(left, bottom, right, top);
	}

	internal readonly record struct TileInfo(int Index, (int X, int Y) Middle, (int X, int Y, int Width, int Height) Rectangle,
		TileExtent Land, TileExtent Beach, TileExtent Border);
	internal sealed record LandTile(TileInfo Info, CMeshArrays Land, CMeshArrays? Beach, CMeshArrays? Border);
	internal sealed record Batch(int Index, int Middle, (float X0, float Z0, float X1, float Z1) Area, CMeshArrays Mesh);
	internal sealed record TreeBatch(int Type, int[] Provinces, CMeshArrays Mesh);
	internal sealed record MarkBatch(int Tile, CMeshArrays Mesh);
	internal sealed record PreparedSurface(IReadOnlyList<LandTile> Land, IReadOnlyList<Batch> Sea,
		IReadOnlyList<Batch> WaterBorders, IReadOnlyList<Batch> Rivers, IReadOnlyList<Batch> Surf,
		TreeBatch[][] Trees, FrozenDictionary<int, MarkBatch> Marks, ushort[] SeaSamples, ushort[] FogSamples)
	{
		internal CMeshArrays Polar { get; } = PreparePolar();
	}

	internal static PreparedSurface PrepareSurface(CMap map, CMapCache cache,
		CBorderCache corners, CPreparedEffects effects, int exitWidth, string folder, Action<string> status)
	{
		int columns = map.Width / CQuadTile.Size + 1;
		var tiles = CQuadCache.Load(cache, message => throw new InvalidDataException(message));
		var land = effects.Spatial(TerrainFile, Way(0).Land, LandStates, Shared);
		var beach = effects.Spatial(TerrainFile, Way(0).Beach, BeachStates, Shared);
		var borders = effects.Spatial(TerrainFile, BorderTechnique, BorderStates, Shared);
		var filled = new LandTile[tiles.Count];
		System.Threading.Tasks.Parallel.For(0, tiles.Count, index =>
		{
			CQuadTile tile = tiles[index];
			CMeshArrays landArrays = FillLand(map.Width / 256f, tile.LandIndices, tile.LandProvinces.Length, land,
				(semantic, vertexIndex) => semantic switch
				{
					"POSITION" => new Vector4(tile.LandPositions[2 * vertexIndex], tile.LandPositions[2 * vertexIndex + 1], 0, 1),
					"TEXCOORD0" => new Vector4(tile.LandProvinces[vertexIndex] & 0xFF, tile.LandProvinces[vertexIndex] >> 8, 0, 1),
					_ => null,
				});
			CMeshArrays? beachArrays = tile.BeachIndices.Length == 0 ? null
				: Fill(tile.BeachIndices, tile.BeachColours.Length, beach,
					(semantic, vertexIndex) => semantic switch
					{
						"POSITION" => new Vector4(tile.BeachPositions[2 * vertexIndex], tile.BeachPositions[2 * vertexIndex + 1], 0, 1),
						"COLOR0" => Colour(tile.BeachColours[vertexIndex]),
						_ => null,
					});

			CMeshArrays? borderArrays = tile.BorderIndices.Length == 0 || tile.BorderColours.Length == 0 ? null
				: Fill(tile.BorderIndices, tile.BorderColours.Length, borders,
					(semantic, vertexIndex) => semantic switch
					{
						"POSITION" => new Vector4(tile.BorderShorts[4 * vertexIndex], tile.BorderShorts[4 * vertexIndex + 1], tile.BorderShorts[4 * vertexIndex + 2],
							tile.BorderShorts[4 * vertexIndex + 3]),
						"COLOR0" => Colour(tile.BorderColours[vertexIndex]),
						_ => null,
					});
			var info = new TileInfo(tile.Index, tile.Middle(columns), tile.LandRectangle(columns),
				Measure(tile.LandPositions, 2), Measure(tile.BeachPositions, 2),
				Measure(tile.BorderShorts, 4, border: true));
			filled[index] = new LandTile(info, landArrays, beachArrays, borderArrays);
		});

		var prepared = new PreparedSurface(Array.AsReadOnly(filled),
			PrepareSea(map, effects.Spatial(WaterFile, "WaterNear", WaterStates)),
			PrepareWaterBorders(map, corners, effects), PrepareRivers(map, cache, effects, exitWidth, status),
			PrepareSurf(tiles, columns, effects.Spatial(SurfFile, "BeachShader", SurfStates, TimedShared), status),
			PrepareTrees(map, effects), PrepareMarks(tiles, effects), SeaSamples(map), FogSamples(map));

		status("DILLEN_SURFACE_PREPARED reused=0");
		return prepared;
	}

	private static IReadOnlyList<Batch> PrepareSea(CMap map, CPreparedShader water)
	{
		var result = new List<Batch>();
		float width = map.Width, height = map.Height;
		const int columns = 256;
		int rows = Math.Clamp((int)MathF.Ceiling(columns * height / width), 8, 512);
		const int span = 32;
		foreach (float dx in new[] { -width, 0f, width })
		{
			for (int startY = 0; startY < rows; startY += span)
			for (int startX = 0; startX < columns; startX += span)
			{
				int endX = Math.Min(startX + span, columns), endY = Math.Min(startY + span, rows);
				int stride = endX - startX + 1;
				var corners = new List<Vector4>(stride * (endY - startY + 1));
				var indices = new List<int>((stride - 1) * (endY - startY) * 6);
				for (int row = startY; row <= endY; row++)
				for (int column = startX; column <= endX; column++)
				{
					float east = column / (float)columns, north = row / (float)rows;
					int first = corners.Count;
					corners.Add(new Vector4(dx + east * width - 0.5f, north * height - 0.5f, east, north));
					if (row == endY || column == endX) continue;
					indices.Add(first); indices.Add(first + 1); indices.Add(first + stride + 1);
					indices.Add(first); indices.Add(first + stride + 1); indices.Add(first + stride);
				}
				var mesh = Fill(indices.ToArray(), corners.Count, water,
					(semantic, index) => semantic == "POSITION" ? corners[index] : null);
				result.Add(new Batch(startX, 0, (corners[0].X, corners[0].Y, corners[^1].X, corners[^1].Y), mesh));
			}
		}
		return result.AsReadOnly();
	}

	private static IReadOnlyList<Batch> PrepareWaterBorders(CMap map, CBorderCache cache, CPreparedEffects effects)
	{
		if (!cache.WaterBorders.Any(tile => tile.Count != 0)) return Array.Empty<Batch>();
		var translation = effects.Spatial(WaterBorderFile, WaterBorderTechnique, WaterBorderStates);
		var result = new List<Batch>();
		int columns = map.Width / CQuadTile.Size + 1;
		for (int index = 0; index < cache.WaterBorders.Length; index++)
		{
			IReadOnlyList<CWaterBorderQuad> quads = cache.WaterBorders[index];
			if (quads.Count == 0)
			{
				continue;
			}

			var indices = new int[quads.Count * 6];
			for (int quadIndex = 0; quadIndex < quads.Count; quadIndex++)
			{
				int first = quadIndex * 4;
				indices[quadIndex * 6] = first;
				indices[quadIndex * 6 + 1] = (first + 1);
				indices[quadIndex * 6 + 2] = (first + 2);
				indices[quadIndex * 6 + 3] = (first + 2);
				indices[quadIndex * 6 + 4] = (first + 3);
				indices[quadIndex * 6 + 5] = first;
			}
			var mesh = Fill(indices, quads.Count * 4, translation,
				(semantic, vertexIndex) =>
				{
					CWaterBorderQuad quad = quads[vertexIndex / 4];
					int corner = vertexIndex % 4;
					return semantic switch
					{
						"POSITION" => new Vector4(quad.X - (corner < 2 ? 1 : 0), quad.Y - (corner is 0 or 3 ? 1 : 0), 0, 1),
						"TEXCOORD0" => new Vector4(corner < 2 ? 0 : 1, corner is 0 or 3 ? 1 : 0, quad.Province, quad.Diagonal),
						_ => null,
					};
				});
			float x0 = float.MaxValue, z0 = float.MaxValue, x1 = float.MinValue, z1 = float.MinValue;
			foreach (CWaterBorderQuad quad in quads)
			{
				x0 = MathF.Min(x0, quad.X - 1);
				x1 = MathF.Max(x1, quad.X);
				z0 = MathF.Min(z0, quad.Y - 1);
				z1 = MathF.Max(z1, quad.Y);
			}
			result.Add(new Batch(index, index % columns * CQuadTile.Size + CQuadTile.Size / 2, (x0, z0, x1, z1), mesh));
		}
		return result.AsReadOnly();
	}

	private static IReadOnlyList<Batch> PrepareRivers(CMap map, CMapCache cache, CPreparedEffects effects,
		int exitWidth, Action<string> status)
	{
		if (map.RiversFile is not { } file) return Array.Empty<Batch>();
		var translation = effects.Spatial(RiverFile, RiverTechnique, RiverStates, TimedShared);
		var result = new List<Batch>();
		byte[] raster = CRiverTracer.Raster(CBitmapFile.Read(file));
		void Warn(string problem) => status($"map: {problem}");
		IReadOnlyList<(int X, int Y)> sources = CMapBin.RiverSources(cache, raster, map.Width, map.Height, Warn);
		List<CRiverPiece> pieces = CRiverTracer.Trace(raster, map.Width, map.Height, sources, map.IsWaterPixel, Warn);
		float frameWidth = 128f / exitWidth;
		List<CRiverStrip> strips = CRiverMeshes.Build(pieces, (east, north) => map.IsSea(map.ProvinceAt(east, north)), frameWidth);
		int columns = map.Width / CQuadTile.Size + 1;
		var byTile = new List<int>?[columns * (map.Height / CQuadTile.Size + 1)];
		for (int offset = 0; offset < pieces.Count; offset++)
		{
			CRiverNode source = pieces[offset].Nodes[0];
			int tile = source.X / CQuadTile.Size + columns * (source.Y / CQuadTile.Size);
			(byTile[tile] ??= new List<int>()).Add(offset);
		}
		for (int tile = 0; tile < byTile.Length; tile++)
		{
			if (byTile[tile] is not { } members) continue;
			int middleX = tile % columns * CQuadTile.Size + CQuadTile.Size / 2;
			var vertices = new List<CRiverVertex>();
			var indices = new List<int>();
			var exitVertices = new List<CRiverVertex>();
			var exitIndices = new List<int>();
			void Flush()
			{
				if (indices.Count > 0)
				{
					result.Add(new Batch(tile, middleX, Covers(vertices), RiverMesh(vertices, indices, translation)));
				}
				vertices.Clear();
				indices.Clear();
			}
			foreach (int offset in members)
			{
				CRiverStrip strip = strips[offset];
				if (vertices.Count + strip.Vertices.Count > MeshVertices)
				{
					Flush();
				}
				Append(vertices, indices, strip.Vertices);
				if (strip.Exit is { } exit)
				{
					Append(exitVertices, exitIndices, exit);
				}
			}
			Flush();
			if (exitIndices.Count > 0)
			{
				result.Add(new Batch(~tile, middleX, Covers(exitVertices), RiverMesh(exitVertices, exitIndices, translation)));
			}
		}
		return result.AsReadOnly();
	}

	private static IReadOnlyList<Batch> PrepareSurf(IReadOnlyList<CQuadTile> tiles, int columns, CPreparedShader translation, Action<string> status)
	{
		var result = new List<Batch>();
		int skipped = 0;
		foreach (CQuadTile tile in tiles)
		{
			CWavePixel[] pixels = CWavePixel.Parse(tile.ShoreRecords);
			if (pixels.Length == 0)
			{
				continue;
			}
			(int midX, int midY) = tile.Middle(columns);
			List<short> shorts = CSurfQuads.Vertices(pixels, midX, midY, out int bad);
			skipped += bad;
			int quads = shorts.Count / 16;
			if (quads == 0) continue;
			var indices = new int[quads * CSurfQuads.Triangles.Length];
			for (int quadIndex = 0; quadIndex < quads; quadIndex++)
			{
				for (int cornerIndex = 0; cornerIndex < CSurfQuads.Triangles.Length; cornerIndex++)
				{
					indices[quadIndex * CSurfQuads.Triangles.Length + cornerIndex] = (4 * quadIndex + CSurfQuads.Triangles[cornerIndex]);
				}
			}
			var mesh = Fill(indices, quads * 4, translation, (semantic, vertexIndex) => semantic == "POSITION"
				? new Vector4(shorts[4 * vertexIndex] + 2 * midX, shorts[4 * vertexIndex + 1] + 2 * midY, shorts[4 * vertexIndex + 2], shorts[4 * vertexIndex + 3])
				: null);

			float x0 = float.MaxValue, z0 = float.MaxValue, x1 = float.MinValue, z1 = float.MinValue;
			for (int vertexIndex = 0; vertexIndex < quads * 4; vertexIndex++)
			{
				float east = (shorts[4 * vertexIndex] + 2 * midX) / 2f;
				float north = (shorts[4 * vertexIndex + 1] + 2 * midY) / 2f;
				x0 = MathF.Min(x0, east);
				x1 = MathF.Max(x1, east);
				z0 = MathF.Min(z0, north);
				z1 = MathF.Max(z1, north);
			}
			result.Add(new Batch(tile.Index, midX, (x0, z0, x1, z1), mesh));
		}
		if (skipped > 0)
		{
			status($"map: {skipped} wave pixels of the quad cache are of no known type and make no surf");
		}
		return result.AsReadOnly();
	}

	private static FrozenDictionary<int, MarkBatch> PrepareMarks(IReadOnlyList<CQuadTile> tiles, CPreparedEffects effects)
	{
		var result = new Dictionary<int, MarkBatch>();
		var key = CEffectKey.Create(CProjectionType.EffectFile, CProjectionType.Technique, EShaderTarget.Spatial,
			null, 0, MarkStates(false), Shared, 0, false);
		if (!effects.Programs.TryGetValue(key, out var program)) return result.ToFrozenDictionary();
		var translation = program.Translation;
		result.Add(-1, new MarkBatch(-1, Fill(CProjectionMarks.SeaTriangles, CProjectionMarks.SeaCorners.Length, translation,
			(semantic, vertex) => semantic == "POSITION"
				? new Vector4(CProjectionMarks.SeaCorners[vertex].X, CProjectionMarks.SeaCorners[vertex].Y, 0, 1)
				: null)));
		for (int index = 0; index < tiles.Count; index++)
		{
			CQuadTile tile = tiles[index];
			for (int group = 0; group < tile.GroupStarts.Count; group++)
			{
				int start = tile.GroupStarts[group];
				int end = group + 1 < tile.GroupStarts.Count ? tile.GroupStarts[group + 1] : tile.LandIndices.Length;
				if (end <= start) continue;
				int province = tile.LandProvinces[tile.LandIndices[start]];
				if (result.ContainsKey(province)) continue;

				var numbers = new Dictionary<ushort, ushort>();
				var used = new List<ushort>();
				var indices = new ushort[end - start];
				for (int offset = start; offset < end; offset++)
				{
					ushort vertex = tile.LandIndices[offset];
					if (!numbers.TryGetValue(vertex, out ushort number))
					{
						number = (ushort)used.Count;
						numbers[vertex] = number;
						used.Add(vertex);
					}
					indices[offset - start] = number;
				}

				var mesh = Fill(indices, used.Count, translation, (semantic, vertexIndex) => semantic == "POSITION"
					? new Vector4(tile.LandPositions[2 * used[vertexIndex]], tile.LandPositions[2 * used[vertexIndex] + 1], 0, 1)
					: null);
				result.Add(province, new MarkBatch(index, mesh));
			}
		}
		return result.ToFrozenDictionary();
	}

	private static TreeBatch[][] PrepareTrees(CMap map, CPreparedEffects effects)
	{
		if (map.TreeTypes.Count == 0 || map.TerrainFile is not { } file) return Array.Empty<TreeBatch[]>();
		var translation = effects.Spatial(TerrainFile, TreeTechnique, TreeStates, Shared);
		var field = CTreeField.Build(CBitmapFile.Read(file).NorthRaster(), map.Width, map.Height,
			map.ProvinceAt, map.IsSea, map.TreeTypeOfIndex, map.TreeRowOfIndex, map.TreeTypes.Select(type => type.Density).ToArray());
		var result = new TreeBatch[field.Tiles.Length][];
		var triangles = new Dictionary<int, int[]>();
		for (int tile = 0; tile < result.Length; tile++)
		{
			var points = field.Tiles[tile];
			var batches = new List<TreeBatch>();
			for (int first = 0; first < points.Count;)
			{
				int type = points[first].Type;
				int end = first + 1;
				while (end < points.Count && points[end].Type == type) end++;
				int count = end - first;
				var provinces = new int[count];
				for (int tree = 0; tree < count; tree++) provinces[tree] = points[first + tree].Province;
				var vertices = field.Vertices(tile, type, null, first, end);
				var mesh = Fill(TreeIndices(triangles, count), count * CTreeField.VerticesPerTree, translation,
					(semantic, vertex) => semantic switch
					{
						"POSITION" => new Vector4(vertices[5 * vertex], vertices[5 * vertex + 1], vertices[5 * vertex + 2], 1),
						"TEXCOORD0" => new Vector4(vertices[5 * vertex + 3], vertices[5 * vertex + 4], 0, 1),
						_ => null,
					});
				batches.Add(new TreeBatch(type, provinces, mesh));
				first = end;
			}
			result[tile] = batches.ToArray();
		}
		return result;
	}

	private static int[] TreeIndices(Dictionary<int, int[]> triangles, int count)
	{
		if (triangles.TryGetValue(count, out var existing)) return existing;
		var result = new int[count * CTreeField.Triangles.Length];
		for (int tree = 0; tree < count; tree++)
			for (int index = 0; index < CTreeField.Triangles.Length; index++)
				result[tree * CTreeField.Triangles.Length + index] = tree * CTreeField.VerticesPerTree + CTreeField.Triangles[index];
		return triangles[count] = result;
	}
}
