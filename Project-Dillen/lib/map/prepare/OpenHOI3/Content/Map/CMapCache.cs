using System;
using System.IO;
using OpenHOI3.Content.Map.Cache;

namespace OpenHOI3.Content.Map;

public sealed class CMapCache
{
	public const string Folder = "map/cache";
	public const string StampFile = "time";
	private readonly string _preparedFolder;

	private CMapCache(CDirectorySettings directories, string preparedFolder)
	{
		Directories = directories;
		_preparedFolder = preparedFolder;
	}

	public CDirectorySettings Directories { get; }

	public string? Find(string name)
	{
		string path = Path.GetFullPath(Path.Combine(_preparedFolder, name.Replace('/', Path.DirectorySeparatorChar)));
		string root = _preparedFolder + Path.DirectorySeparatorChar;
		if (!path.StartsWith(root, OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal))
			throw new InvalidDataException("Map cache paths must remain inside the cache directory");
		return File.Exists(path) ? path : null;
	}

	/// <summary>
	/// Builds/opens a renderer cache from Dillen's dense map and its content fingerprint.
	/// The caller supplies a private cache folder and a stable stamp incorporating the raster, terrain definition and rivers.
	/// </summary>
	public static CMapCache BuildForDillen(CDirectorySettings directories, string cacheFolder, CMap map,
		uint stamp, Action<string>? problem = null)
	{
		problem ??= CDiagnostics.Problem;
		cacheFolder = Path.GetFullPath(cacheFolder);
		if (!HoldsStamp(cacheFolder, stamp) || !IsWhole(cacheFolder, stamp))
		{
			CMapCacheSource source = CMapCacheSource.From(map, problem)
				?? throw new InvalidDataException("Dillen map cache requires a terrain material raster");
			problem($"cache: building Dillen's map geometry in {cacheFolder}");
			CMapCacheBuilder.Build(source, cacheFolder, stamp);
			WriteContents(cacheFolder, stamp);
		}
		return new CMapCache(directories, cacheFolder);
	}

	internal static CMapCache? TryOpenPrepared(CDirectorySettings directories, string cacheFolder, uint expectedStamp)
	{
		cacheFolder = Path.GetFullPath(cacheFolder);
		if (!HoldsStamp(cacheFolder, expectedStamp) || !IsWhole(cacheFolder, expectedStamp)) return null;
		return new CMapCache(directories, cacheFolder);
	}

	public const string ContentsFile = "openhoi3_contents.txt";

	/// <summary>
	/// Whether the cache in the folder is one built here, whole: its list of contents is of this stamp and every file it
	/// names is there at the length it had. The stamp alone does not say so: the original keeps part of a cache in the
	/// install and part in the player's folder, and a player's folder with the stamp and half the files drew a broken map
	/// (2026-11-20). A cache with no list - the original's own, whole or not - is built again, once.
	/// </summary>
	private static bool IsWhole(string folder, uint stamp)
	{
		string path = Path.Combine(folder, ContentsFile);
		if (!File.Exists(path))
		{
			return false;
		}
		string[] lines = File.ReadAllLines(path);
		if (lines.Length < 2 || lines[0] != stamp.ToString("X8"))
		{
			return false;
		}
		for (int index = 1; index < lines.Length; index++)
		{
			int tab = lines[index].IndexOf('\t');
			if (tab <= 0 || !long.TryParse(lines[index][(tab + 1)..], System.Globalization.NumberStyles.None,
				System.Globalization.CultureInfo.InvariantCulture, out long length))
			{
				return false;
			}
			var file = new FileInfo(Path.Combine(folder, lines[index][..tab].Replace('/', Path.DirectorySeparatorChar)));
			if (!file.Exists || file.Length != length)
			{
				return false;
			}
		}
		return true;
	}

	/// <summary>The list of a cache just built: every file under the folder but the list itself, by its path and its length.</summary>
	private static void WriteContents(string folder, uint stamp)
	{
		var lines = new System.Collections.Generic.List<string> { stamp.ToString("X8") };
		string[] files = Directory.GetFiles(folder, "*", SearchOption.AllDirectories);
		Array.Sort(files, StringComparer.Ordinal);
		foreach (string file in files)
		{
			string relative = Path.GetRelativePath(folder, file).Replace(Path.DirectorySeparatorChar, '/');
			if (relative != ContentsFile)
			{
				lines.Add(relative + "\t" + new FileInfo(file).Length.ToString(System.Globalization.CultureInfo.InvariantCulture));
			}
		}
		File.WriteAllLines(Path.Combine(folder, ContentsFile), lines);
	}

	private static bool HoldsStamp(string folder, uint stamp)
	{
		string path = Path.Combine(folder, StampFile);
		if (!File.Exists(path))
		{
			return false;
		}
		byte[] stored = File.ReadAllBytes(path);
		return stored.Length >= 4 && BitConverter.ToUInt32(stored, 0) == stamp;
	}
}
