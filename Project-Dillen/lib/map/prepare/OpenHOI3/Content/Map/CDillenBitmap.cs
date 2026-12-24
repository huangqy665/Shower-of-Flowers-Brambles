using System;
using System.IO;

namespace OpenHOI3.Content.Map;

/// <summary>Material-only indexed bitmap export for the unmodified OpenHOI3 raster readers.</summary>
public static class CDillenBitmap
{
	/// <summary>Writes top-down bytes as a standard 8-bit BMP. Province identity is never encoded through this helper.</summary>
	public static void Write(string path, int width, int height, ReadOnlySpan<byte> topDownPixels)
	{
		if (width <= 0 || height <= 0 || topDownPixels.Length != checked(width * height))
			throw new ArgumentException("Material raster dimensions do not match the pixel payload");
		int stride = checked((width + 3) & ~3);
		const int offset = 14 + 40 + 256 * 4;
		Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
		using var writer = new BinaryWriter(File.Create(path));
		writer.Write((byte)'B'); writer.Write((byte)'M');
		writer.Write(checked(offset + stride * height)); writer.Write(0); writer.Write(offset);
		writer.Write(40); writer.Write(width); writer.Write(height);
		writer.Write((short)1); writer.Write((short)8); writer.Write(0);
		writer.Write(checked(stride * height)); writer.Write(2835); writer.Write(2835);
		writer.Write(256); writer.Write(256);
		for (int itemIndex = 0; itemIndex < 256; itemIndex++)
		{
			writer.Write((byte)itemIndex); writer.Write((byte)itemIndex); writer.Write((byte)itemIndex); writer.Write((byte)0);
		}
		byte[] pad = new byte[stride - width];
		for (int pointY = height - 1; pointY >= 0; pointY--)
		{
			writer.Write(topDownPixels.Slice(pointY * width, width));
			writer.Write(pad);
		}
	}
}
