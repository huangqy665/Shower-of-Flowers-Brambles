using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using OpenHOI3.Content.Map;
using OpenHOI3.Content.Shaders;
using OpenHOI3.Interface.Map;

namespace OpenHOI3.Map;

public partial class CMapSurface
{
	private const int RasterSize = 1024;
	private const int MeshVertices = 65535;
	private const ushort Near = ushort.MaxValue;

	internal sealed class CMeshArrays
	{
		public required int Count { get; init; }
		public required Vector3[] Vertices { get; init; }
		public required int[] Indices { get; init; }
		public Vector2[]? Uv { get; set; }
		public Vector2[]? Uv2 { get; set; }
		public Vector4[]? Colours { get; set; }
		public float[]?[] Custom { get; } = new float[]?[4];
	}

	private static CMeshArrays Fill(ushort[] indices, int count, CPreparedShader? translation, Func<string, int, Vector4?> source)
		=> Fill(indices.Select(index => (int)index).ToArray(), count, translation, source);

	private static CMeshArrays Fill(int[] indices, int count, CPreparedShader? translation, Func<string, int, Vector4?> source)
	{
		var made = new CMeshArrays
		{
			Count = count,
			Vertices = new Vector3[count],
			Indices = indices,
		};
		foreach (CShaderVertexInput input in translation?.Inputs ?? Array.Empty<CShaderVertexInput>())
		{
			switch (input.Channel)
			{
				case "VERTEX":
					for (int vertex = 0; vertex < count; vertex++)
					{
						Vector4 value = source(input.Semantic, vertex) ?? Vector4.UnitW;
						made.Vertices[vertex] = new Vector3(value.X, value.Y, value.Z);
					}
					break;
				case "UV" or "UV2":
					var uv = new Vector2[count];
					for (int vertex = 0; vertex < count; vertex++)
					{
						Vector4 value = source(input.Semantic, vertex) ?? Vector4.Zero;
						uv[vertex] = new Vector2(value.X, value.Y);
					}
					if (input.Channel == "UV")
					{
						made.Uv = uv;
					}
					else
					{
						made.Uv2 = uv;
					}
					break;
				case "COLOR":
					var colours = new Vector4[count];
					for (int vertex = 0; vertex < count; vertex++)
					{
						colours[vertex] = source(input.Semantic, vertex) ?? Vector4.One;
					}
					made.Colours = colours;
					break;
				case "CUSTOM0" or "CUSTOM1" or "CUSTOM2" or "CUSTOM3":
					int slot = input.Channel[^1] - '0';
					var custom = new float[count * 4];
					for (int vertex = 0; vertex < count; vertex++)
					{
						Vector4 value = source(input.Semantic, vertex) ?? Vector4.UnitW;
						custom[4 * vertex] = value.X;
						custom[4 * vertex + 1] = value.Y;
						custom[4 * vertex + 2] = value.Z;
						custom[4 * vertex + 3] = value.W;
					}
					made.Custom[slot] = custom;
					break;
			}
		}
		return made;
	}

	private static CMeshArrays FillLand(float maxEdge, ushort[] indices, int count,
		CPreparedShader? translation, Func<string, int, Vector4?> source)
	{
		if (count == 0 || translation is null) return Fill(indices, count, translation, source);
		string[] semantics = translation.Inputs.Select(input => input.Semantic).Append("POSITION").Distinct().ToArray();
		var attributes = semantics.ToDictionary(name => name,
			name => Enumerable.Range(0, count).Select(vertex => source(name, vertex) ?? Vector4.UnitW).ToList());
		List<Vector4> positions = attributes["POSITION"];
		var midpoints = new Dictionary<(int, int), int>();
		var pending = new Stack<(int First, int Second, int Third)>();
		var result = new List<int>(indices.Length);
		float squared = MathF.Max(0.0001f, maxEdge * maxEdge);
		int Midpoint(int first, int second)
		{
			var key = first < second ? (first, second) : (second, first);
			if (midpoints.TryGetValue(key, out int found)) return found;
			int index = positions.Count;
			foreach (List<Vector4> values in attributes.Values) values.Add((values[first] + values[second]) * 0.5f);
			midpoints.Add(key, index);
			return index;
		}
		float Edge(int first, int second)
		{
			Vector4 delta = positions[first] - positions[second];
			return delta.X * delta.X + delta.Y * delta.Y;
		}
		for (int offset = 0; offset + 2 < indices.Length; offset += 3)
		{
			pending.Push((indices[offset], indices[offset + 1], indices[offset + 2]));
			while (pending.TryPop(out var triangle))
			{
				int first = triangle.First, second = triangle.Second, third = triangle.Third;
				float ab = Edge(first, second), bc = Edge(second, third), ca = Edge(third, first);
				if (MathF.Max(ab, MathF.Max(bc, ca)) <= squared)
				{
					result.Add(first); result.Add(second); result.Add(third);
				}
				else if (ab >= bc && ab >= ca)
				{
					int middle = Midpoint(first, second);
					pending.Push((first, middle, third));
					pending.Push((middle, second, third));
				}
				else if (bc >= ca)
				{
					int middle = Midpoint(second, third);
					pending.Push((first, second, middle));
					pending.Push((first, middle, third));
				}
				else
				{
					int middle = Midpoint(third, first);
					pending.Push((first, second, middle));
					pending.Push((middle, second, third));
				}
				if (positions.Count > 4_000_000) throw new InvalidOperationException("Map tile exceeds the curved mesh vertex budget.");
			}
		}
		return Fill(result.ToArray(), positions.Count, translation, (semantic, index) => attributes.TryGetValue(semantic, out var values) ? values[index] : null);
	}

	private static CMeshArrays PreparePolar()
	{
		const int columns = 256, rows = 24;
		var points = new Vector3[2 * (rows + 1) * (columns + 1)];
		var indices = new int[2 * rows * columns * 6];
		int vertex = 0, offset = 0;
		foreach (float side in new[] { -1f, 1f })
		{
			for (int row = 0; row <= rows; row++)
			for (int column = 0; column <= columns; column++)
			{
				int first = vertex;
				points[vertex++] = new Vector3(column / (float)columns, row / (float)rows, side);
				if (column == columns || row == rows) continue;
				indices[offset++] = first;
				indices[offset++] = first + 1;
				indices[offset++] = first + columns + 2;
				indices[offset++] = first;
				indices[offset++] = first + columns + 2;
				indices[offset++] = first + columns + 1;
			}
		}
		return new CMeshArrays { Count = points.Length, Vertices = points, Indices = indices };
	}

	private static (float X0, float Z0, float X1, float Z1) Covers(List<CRiverVertex> vertices)
	{
		float x0 = float.MaxValue, z0 = float.MaxValue, x1 = float.MinValue, z1 = float.MinValue;
		foreach (CRiverVertex vertex in vertices)
		{
			x0 = MathF.Min(x0, vertex.Position.X);
			x1 = MathF.Max(x1, vertex.Position.X);
			z0 = MathF.Min(z0, vertex.Position.Z);
			z1 = MathF.Max(z1, vertex.Position.Z);
		}
		return (x0, z0, x1, z1);
	}

	private static void Append(List<CRiverVertex> vertices, List<int> indices, IReadOnlyList<CRiverVertex> strip)
	{
		int first = vertices.Count;
		vertices.AddRange(strip);
		foreach (int index in CRiverStrip.StripTriangles(strip.Count))
		{
			indices.Add(first + index);
		}
	}

	private static CMeshArrays RiverMesh(List<CRiverVertex> vertices, List<int> indices, CPreparedShader? translation)
	{
		return Fill(indices.ToArray(), vertices.Count, translation, (semantic, vertex) => semantic switch
		{
			"POSITION" => new Vector4(vertices[vertex].Position.X, vertices[vertex].Position.Y, vertices[vertex].Position.Z, 1),
			"TEXCOORD0" => new Vector4(vertices[vertex].Body.X, vertices[vertex].Body.Y, 0, 1),
			"TEXCOORD1" => new Vector4(vertices[vertex].Flow.X, vertices[vertex].Flow.Y, 0, 1),
			_ => null,
		});
	}

	private static Vector4 Colour(uint packed)
	{
		return new Vector4((packed >> 16) & 0xFF, (packed >> 8) & 0xFF, packed & 0xFF, packed >> 24) / 255f;
	}

	private static ushort[] SeaSamples(CMap map)
	{
		ReadOnlySpan<ushort> raster = map.Raster;
		var samples = new ushort[RasterSize * RasterSize];
		for (int scanline = 0; scanline < RasterSize; scanline++)
		{
			int row = (int)((long)scanline * map.Height / RasterSize);
			for (int column = 0; column < RasterSize; column++)
			{
				samples[scanline * RasterSize + column] = raster[row * map.Width + (int)((long)column * map.Width / RasterSize)];
			}
		}
		return samples;
	}

	private static ushort[] FogSamples(CMap map)
	{
		ReadOnlySpan<ushort> raster = map.Raster;
		int width = map.Width;
		int height = map.Height;
		var samples = new ushort[RasterSize * RasterSize * 4];
		for (int scanline = 0; scanline < RasterSize; scanline++)
		{
			float yf = (float)scanline * height / RasterSize;
			int y0 = Math.Clamp((int)MathF.Floor(yf + 0.5f), 0, height - 1);
			int y1 = Math.Clamp((int)MathF.Floor(yf + 1.5f), 0, height - 1);
			for (int column = 0; column < RasterSize; column++)
			{
				float xf = (float)column * width / RasterSize;
				int x0 = Math.Clamp((int)MathF.Floor(xf + 0.5f), 0, width - 1);
				int x1 = Math.Clamp((int)MathF.Floor(xf + 1.5f), 0, width - 1);
				int at = (scanline * RasterSize + column) * 4;
				samples[at] = Sample(map, raster, x0, y0);
				samples[at + 1] = Sample(map, raster, x1, y0);
				samples[at + 2] = Sample(map, raster, x0, y1);
				samples[at + 3] = Sample(map, raster, x1, y1);
			}
		}
		return samples;
	}

	private static ushort Sample(CMap map, ReadOnlySpan<ushort> raster, int column, int scanline)
	{
		ushort id = raster[scanline * map.Width + column];
		if (id > 0)
		{
			return id;
		}
		for (int distance = 1; distance <= 3; distance++)
		{
			if (Province(map, raster, column - distance, scanline) || Province(map, raster, column + distance, scanline) ||
				Province(map, raster, column, scanline - distance) || Province(map, raster, column, scanline + distance))
			{
				return Near;
			}
		}
		return 0;
	}

	private static bool Province(CMap map, ReadOnlySpan<ushort> raster, int column, int scanline)
	{
		return column >= 0 && scanline >= 0 && column < map.Width && scanline < map.Height && raster[scanline * map.Width + column] > 0;
	}
}
