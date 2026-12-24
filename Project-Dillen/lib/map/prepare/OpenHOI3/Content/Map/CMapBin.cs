using System;
using System.Collections.Generic;
using System.IO;

namespace OpenHOI3.Content.Map;

public static class CMapBin
{
	public const string File = "map.bin";

	/// <summary>The bytes before the count of sources: "MAP_CACHE", padding and two numbers.</summary>
	public const int Head = 20;

	/// <summary>The rivers' sources as the file holds them, x a column and y counted from the south; null where it does not read.</summary>
	public static (int X, int Y)[]? RiverSources(byte[] map)
	{
		if (map.Length < Head + 4)
		{
			return null;
		}
		int count = BitConverter.ToInt32(map, Head);
		if (count < 0 || Head + 4 + 8L * count > map.Length)
		{
			return null;
		}
		var sources = new (int X, int Y)[count];
		for (int itemIndex = 0; itemIndex < count; itemIndex++)
		{
			int at = Head + 4 + 8 * itemIndex;
			sources[itemIndex] = (BitConverter.ToInt32(map, at), BitConverter.ToInt32(map, at + 4));
		}
		return sources;
	}

	/// <summary>
	/// The rivers' sources a current map.bin holds; or, where it is missing, does not read or is older than a file it is
	/// built from, the sources its builder would write - every index-0 pixel of the river bitmap by rows from the south and
	/// then from the west [exe] - and why told.
	/// </summary>
	public static IReadOnlyList<(int X, int Y)> RiverSources(CMapCache cache, byte[] rivers, int width, int height,
		Action<string> problem)
	{
		if (cache.Find(File) is not { } path)
		{
			problem($"rivers: no {CMapCache.Folder}/{File}; the sources are taken from the river bitmap as its builder takes them");
		}
		else if (RiverSources(System.IO.File.ReadAllBytes(path)) is { } held)
		{
			return held;
		}
		else
		{
			problem($"rivers: {path} does not read; the sources are taken from the river bitmap as its builder takes them");
		}
		return BitmapSources(rivers, width, height);
	}

	/// <summary>The sources map.bin's builder writes: every pixel of index 0, by rows from the south and then from the west [exe].</summary>
	public static List<(int X, int Y)> BitmapSources(byte[] rivers, int width, int height)
	{
		var sources = new List<(int X, int Y)>();
		for (int pointY = 0; pointY < height; pointY++)
		{
			for (int pointX = 0; pointX < width; pointX++)
			{
				if (rivers[pointY * width + pointX] == 0)
				{
					sources.Add((pointX, pointY));
				}
			}
		}
		return sources;
	}
}
