using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

namespace OpenHOI3.Content.Shaders;

public static class CFxEffectReader
{
	public const string Folder = "gfx/FX";

	public static CFxEffect? Read(CDirectorySettings directories, string fileName)
	{
		return Read(name => ReadLayered(directories, name), fileName);
	}

	public static CFxEffect? Read(IReadOnlyList<string> folders, string fileName)
	{
		return Read(name => folders.Select(folder => Path.Combine(folder, name)).FirstOrDefault(File.Exists) is { } path
			? ReadText(path)
			: null, fileName);
	}

	public static CFxEffect? Read(Func<string, string?> readFile, string fileName)
	{
		if (readFile(fileName) is not { } source)
		{
			return null;
		}
		var problems = new List<string>();
		string text = CFxPreprocessor.Process(source, readFile, problems.Add);
		CFxEffect effect = CFxParser.Parse(text);
		return effect with { Problems = problems.Concat(effect.Problems).ToList() };
	}

	private static string? ReadLayered(CDirectorySettings directories, string name)
	{
		string path = directories.Resolve(Folder + "/" + name);
		return File.Exists(path) ? ReadText(path) : null;
	}

	private static string ReadText(string path) => Encoding.Latin1.GetString(File.ReadAllBytes(path));
}
