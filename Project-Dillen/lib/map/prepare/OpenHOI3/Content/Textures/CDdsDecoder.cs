using System;
using System.IO;

namespace OpenHOI3.Content.Textures;

public static class CDdsDecoder
{
	/// <summary>Whether this reads the format the header gives.</summary>
	public static bool Reads(CDdsHeader header)
	{
		return !header.IsCubeOrVolume && (header.IsBlockCompressed || CMaskedPixels.Reads(header));
	}

	/// <summary>The full-size picture of a DDS file, header first; an <see cref="InvalidDataException"/> says why where it cannot be.</summary>
	public static CDecodedImage Decode(ReadOnlySpan<byte> file, CDdsHeader header)
	{
		if (!Reads(header))
		{
			throw new InvalidDataException(header.IsCubeOrVolume
				? "a cube map or a volume"
				: $"pixel format {(header.FourCc.Length > 0 ? header.FourCc : $"{header.PixelFlags:x} of {header.RgbBitCount} bits")} is not one read here");
		}
		if (!header.IsBlockCompressed)
		{
			return CMaskedPixels.Decode(file, header);
		}
		int needed = CDxtBlocks.LevelBytes(header.Width, header.Height, header.BlockBytes);
		if (header.Width <= 0 || header.Height <= 0 || file.Length < CDdsHeader.Size + needed)
		{
			throw new InvalidDataException($"the file ends at {file.Length} bytes where its {header.FourCc} picture of "
				+ $"{header.Width} by {header.Height} needs {CDdsHeader.Size + needed}");
		}
		return CDxtBlocks.Decode(file[CDdsHeader.Size..], header.Width, header.Height, header.FourCc);
	}
}
