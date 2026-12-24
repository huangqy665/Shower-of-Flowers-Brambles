using System;
using System.Buffers;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using OpenHOI3.Content.Map;
using OpenHOI3.Interface.Map;

namespace OpenHOI3.Map;

public partial class CMapSurface
{
	private sealed class BufferBank(int mask, int stride)
	{
		internal readonly List<CMeshArrays> Meshes = new();
		internal int Words;

		private static void Scatter(ReadOnlySpan<float> input, Span<float> output, int width, int spacing, ref int offset)
		{
			if (input.IsEmpty) return;
			if (input.Length != output.Length / spacing * width)
				throw new InvalidDataException("Invalid surface vertex channel length.");
			for (int source = 0, target = offset; source < input.Length; source += width, target += spacing)
				input.Slice(source, width).CopyTo(output.Slice(target, width));
			offset += width;
		}

		internal void Write(BinaryWriter output)
		{
			output.Write(mask);
			output.Write(Meshes.Count);
			foreach (var mesh in Meshes)
			{
				output.Write(mesh.Vertices.Length);
				output.Write(mesh.Indices.Length);
			}
			int capacity = checked(Meshes.Max(mesh => mesh.Vertices.Length) * stride);
			float[] scratch = ArrayPool<float>.Shared.Rent(capacity);
			try
			{
				foreach (var mesh in Meshes)
				{
					var vertices = scratch.AsSpan(0, mesh.Vertices.Length * stride);
					int offset = 0;
					Scatter(MemoryMarshal.Cast<System.Numerics.Vector3, float>(mesh.Vertices.AsSpan()), vertices, 3, stride, ref offset);
					Scatter(MemoryMarshal.Cast<System.Numerics.Vector2, float>(mesh.Uv.AsSpan()), vertices, 2, stride, ref offset);
					Scatter(MemoryMarshal.Cast<System.Numerics.Vector2, float>(mesh.Uv2.AsSpan()), vertices, 2, stride, ref offset);
					Scatter(MemoryMarshal.Cast<System.Numerics.Vector4, float>(mesh.Colours.AsSpan()), vertices, 4, stride, ref offset);
					foreach (var custom in mesh.Custom) Scatter(custom, vertices, 4, stride, ref offset);
					if (offset != stride) throw new InvalidDataException("Invalid surface stride.");
					output.Write(MemoryMarshal.AsBytes(vertices));
				}
			}
			finally { ArrayPool<float>.Shared.Return(scratch); }
			foreach (var mesh in Meshes) output.Write(MemoryMarshal.AsBytes(mesh.Indices.AsSpan()));
		}
	}

	internal static void Write(BinaryWriter output, PreparedSurface prepared, CMap map, CBorderCache corners)
	{
		const int bankLimit = 16 * 1024 * 1024;
		var banks = new List<BufferBank>();
		var current = new Dictionary<int, int>();
		using var descriptors = new MemoryStream();
		using var writer = new BinaryWriter(descriptors);
		void Values<T>(T[]? values) where T : unmanaged
		{
			writer.Write(values?.Length ?? 0);
			writer.Write(MemoryMarshal.AsBytes(values.AsSpan()));
		}

		void MeshData(CMeshArrays mesh)
		{
			if (mesh.Indices.Length == 0)
			{
				writer.Write(-1);
				return;
			}
			if (mesh.Indices.Length % 3 != 0 || mesh.Indices.Any(index => (uint)index >= mesh.Vertices.Length))
				throw new InvalidDataException("Invalid surface triangle indices.");
			int mask = 1, stride = 3;
			if (mesh.Uv is { Length: > 0 }) { mask |= 2; stride += 2; }
			if (mesh.Uv2 is { Length: > 0 }) { mask |= 4; stride += 2; }
			if (mesh.Colours is { Length: > 0 }) { mask |= 8; stride += 4; }
			for (int slot = 0; slot < mesh.Custom.Length; ++slot)
				if (mesh.Custom[slot] is { Length: > 0 }) { mask |= 16 << slot; stride += 4; }
			int words = checked(mesh.Vertices.Length * stride + mesh.Indices.Length);
			if (words > bankLimit) throw new InvalidDataException("Surface mesh exceeds the static bank limit.");
			if (!current.TryGetValue(mask, out int index) || banks[index].Words + words > bankLimit)
			{
				current[mask] = index = banks.Count;
				banks.Add(new BufferBank(mask, stride));
			}
			var bank = banks[index];
			writer.Write(index);
			writer.Write(bank.Meshes.Count);
			bank.Meshes.Add(mesh);
			bank.Words += words;
		}

		void Extent(TileExtent extent)
		{
			writer.Write(extent.Left);
			writer.Write(extent.Bottom);
			writer.Write(extent.Right);
			writer.Write(extent.Top);
		}

		void Batches(IReadOnlyList<Batch> batches)
		{
			writer.Write(batches.Count);
			foreach (var batch in batches)
			{
				writer.Write(batch.Index);
				writer.Write(batch.Middle);
				writer.Write(batch.Area.X0);
				writer.Write(batch.Area.Z0);
				writer.Write(batch.Area.X1);
				writer.Write(batch.Area.Z1);
				MeshData(batch.Mesh);
			}
		}

		writer.Write(map.Width);
		writer.Write(map.Height);
		writer.Write(CQuadTile.Size);
		writer.Write(CTreeField.TileSize);
		Values(map.TerrainSheetHeights.ToArray());
		Values(map.BorderHeights.ToArray());
		writer.Write(map.BorderCutoff);
		writer.Write(map.ProvinceCount);
		for (int province = 0; province < map.ProvinceCount; province++)
		{
			writer.Write(map.IsSea(province));
			var shape = map.Shapes[province];
			writer.Write(shape.MinX);
			writer.Write(shape.MinY);
			writer.Write(shape.MaxX);
			writer.Write(shape.MaxY);
			writer.Write(shape.PixelCount);
			var edges = map.Edges[province];
			writer.Write(edges.Length);
			foreach (var edge in edges) writer.Write(edge.To);
			if (province >= corners.Pairs.Length)
			{
				writer.Write(0);
				continue;
			}
			var pairs = corners.Pairs[province];
			writer.Write(pairs.Count);
			foreach (var (column, row) in pairs)
			{
				var corner = corners.At(column, row);
				writer.Write(unchecked((byte)((corner?.Country ?? 0) * 8)));
				writer.Write(unchecked((byte)((corner?.Diagonal ?? 0) * 8)));
				writer.Write((byte)0);
				writer.Write(unchecked((byte)((corner?.Province ?? 0) * 8)));
			}
		}
		writer.Write(map.TreeTypes.Count);
		foreach (var type in map.TreeTypes)
		{
			writer.Write(type.Name);
			writer.Write("map/" + type.Texture.Replace('\\', '/'));
			writer.Write(type.Density);
		}
		writer.Write(prepared.Land.Count);
		foreach (var tile in prepared.Land)
		{
			var info = tile.Info;
			writer.Write(info.Index);
			writer.Write(info.Middle.X);
			writer.Write(info.Middle.Y);
			writer.Write(info.Rectangle.X);
			writer.Write(info.Rectangle.Y);
			writer.Write(info.Rectangle.Width);
			writer.Write(info.Rectangle.Height);
			Extent(info.Land);
			Extent(info.Beach);
			Extent(info.Border);
			MeshData(tile.Land);
			writer.Write(tile.Beach != null);
			if (tile.Beach != null) MeshData(tile.Beach);
			writer.Write(tile.Border != null);
			if (tile.Border != null) MeshData(tile.Border);
		}
		Batches(prepared.Sea);
		Batches(prepared.WaterBorders);
		Batches(prepared.Rivers);
		Batches(prepared.Surf);
		writer.Write(prepared.Trees.Length);
		foreach (var tile in prepared.Trees)
		{
			writer.Write(tile.Length);
			foreach (var batch in tile)
			{
				writer.Write(batch.Type);
				Values(batch.Provinces);
				MeshData(batch.Mesh);
			}
		}
		writer.Write(prepared.Marks.Count);
		foreach (var (province, batch) in prepared.Marks.OrderBy(pair => pair.Key))
		{
			writer.Write(province);
			writer.Write(batch.Tile);
			MeshData(batch.Mesh);
		}
		Values(prepared.SeaSamples);
		Values(prepared.FogSamples);
		MeshData(prepared.Polar);
		writer.Flush();
		output.Write(banks.Count);
		foreach (var bank in banks) bank.Write(output);
		descriptors.WriteTo(output.BaseStream);
	}
}
