using System;
using System.Collections.Generic;
using System.Globalization;
using OpenHOI3.Content.Clausewitz;
using OpenHOI3.Sim;
using OpenHOI3.Sim.Provinces;

namespace OpenHOI3.Content.Map;

/// <summary>
/// Reads the terrain categories and works out which one each province is.
///
/// A province's terrain is the one painted most often on its own pixels in a small
/// square around where its name is written. That is the original's rule, read out of
/// it: see <c>docs/mechanics/map.md</c>, section 9.
/// </summary>
public static class CTerrainReader
{
	/// <summary>The side of the square a land province's terrain is counted in, in pixels.</summary>
	public const int Window = 20;

	/// <summary>
	/// The one province the original names by number: its terrain is whatever is painted
	/// at its text position, with nothing counted.
	/// </summary>
	public const int ProvinceTakenAtItsText = 1737;

	/// <summary>What a terrain category is read with here; any other key is reported (clausewitz.md, section 3).</summary>
	private static readonly HashSet<string> CategoryKeys = new(StringComparer.OrdinalIgnoreCase)
	{
		"movement_cost", "attack", "defence", "humidity", "attrition", "precipitation", "temperature", "is_water", "color",
	};

	/// <summary>The figures among them, each read as nought where it is no number.</summary>
	private static readonly HashSet<string> CategoryNumbers = new(StringComparer.OrdinalIgnoreCase)
	{
		"movement_cost", "attack", "defence", "humidity", "attrition", "precipitation", "temperature",
	};

	/// <summary>
	/// What a terrain colour entry holds. <c>has_texture</c> and <c>altitude</c> the original stores and nothing of it
	/// reads (<c>reversing/findings/FINDINGS-fontterrain.md</c>, section 2), so they are taken and passed over unsaid.
	/// </summary>
	private static readonly HashSet<string> EntryKeys = new(StringComparer.OrdinalIgnoreCase)
	{
		"type", "color", "tree", "tree_density", "priority", "has_texture", "altitude",
	};

	/// <summary>What the terrain definition file declares.</summary>
	/// <param name="Categories">In file order.</param>
	/// <param name="CategoryOfIndex">
	/// For each of the bitmap's 256 palette indices, which category it paints, or -1.
	/// </param>
	public readonly record struct Definition(CTerrain[] Categories, int[] CategoryOfIndex)
	{
		/// <summary>For each palette index, the trees.txt entry its palette entry's <c>tree</c> names, or null.</summary>
		public string?[]? TreeOfIndex { get; init; }

		/// <summary>For each palette index, the line of the file its entry's <c>tree</c> is on, for a report; nought for none.</summary>
		public int[]? TreeLineOfIndex { get; init; }

		/// <summary>
		/// For each palette index, d: the entry's <c>tree_density</c>, or where it gives none 4 less the index's place in its
		/// <c>color</c> list, never below nought. Not a density: the row of the tree sheet, 4 − d, and no trees at nought
		/// (<c>reversing/findings/FINDINGS-mapdraw.md</c>, C.8).
		/// </summary>
		public int[]? TreeRowOfIndex { get; init; }

		/// <summary>For each palette index, its entry's <c>priority</c>: which entry of the texture sheet it draws; -1 where it gives none.</summary>
		public int[]? PriorityOfIndex { get; init; }

		/// <summary>The file's <c>terrain</c>, how many entries the texture sheet has; 256 where it does not say.</summary>
		public int PaletteSize { get; init; }
	}

	/// <summary>
	/// The file is a <c>categories</c> block, then one entry per palette index: a
	/// <c>type</c> naming a category and a <c>color</c> list holding the index.
	/// </summary>
	public static Definition ReadDefinition(string path, Action<string> warn)
	{
		ClausewitzNode root = ClausewitzParser.ParseFile(path);

		var categories = new List<CTerrain>();
		var indexByName = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
		ClausewitzNode? block = root.Get("categories");
		if (block is not null)
		{
			foreach (ClausewitzNode category in block.Children)
			{
				if (category.Key is null || !category.IsBlock || indexByName.ContainsKey(category.Key))
				{
					// Said, where it was passed over (clausewitz.md, section 3).
					warn(CDiagnostics.Located(path, category.Line, $"categories: '{category.Key ?? category.Value}' is " +
						(category.Key is not null && indexByName.ContainsKey(category.Key) ? "given again; the first stands" : "no category")));
					continue;
				}
				foreach (ClausewitzNode part in category.Children)
				{
					if (part.Key is null || !CategoryKeys.Contains(part.Key))
					{
						warn(CDiagnostics.Located(path, part.Line,
							$"{category.Key}: '{part.Key ?? part.Value}' is no key a terrain is read with here; passed over"));
					}
					else if (CategoryNumbers.Contains(part.Key) && !CFixedPoint.TryParse(part.Value, out _))
					{
						warn(CDiagnostics.Located(path, part.Line,
							$"{category.Key}: {part.Key} = {part.Value} is no number; read as nought"));
					}
				}
				indexByName[category.Key] = categories.Count;
				CFixedPoint.TryParse(category.GetString("movement_cost"), out CFixedPoint movementCost);
				CFixedPoint.TryParse(category.GetString("attack"), out CFixedPoint attack);
				CFixedPoint.TryParse(category.GetString("defence"), out CFixedPoint defence);
				CFixedPoint.TryParse(category.GetString("humidity"), out CFixedPoint humidity);
				CFixedPoint.TryParse(category.GetString("attrition"), out CFixedPoint attrition);
				CFixedPoint.TryParse(category.GetString("precipitation"), out CFixedPoint precipitation);
				CFixedPoint.TryParse(category.GetString("temperature"), out CFixedPoint temperature);
				categories.Add(new CTerrain(category.Key, category.GetBool("is_water"),
					category.GetRgb("color", CColor.Gray))
				{
					MovementCost = movementCost,
					Attack = attack,
					Defence = defence,
					Humidity = humidity,
					Attrition = attrition,
					Precipitation = precipitation,
					Temperature = temperature,
				});
			}
		}

		var categoryOfIndex = new int[256];
		Array.Fill(categoryOfIndex, -1);
		var treeOfIndex = new string?[256];
		var treeLineOfIndex = new int[256];
		var treeRowOfIndex = new int[256];
		var priorityOfIndex = new int[256];
		Array.Fill(priorityOfIndex, -1);

		foreach (ClausewitzNode entry in root.Children)
		{
			if (entry.Key is null || !entry.IsBlock
				|| entry.Key.Equals("categories", StringComparison.OrdinalIgnoreCase))
			{
				continue;
			}
			string type = entry.GetString("type");
			ClausewitzNode? indices = entry.Get("color");
			if (type.Length == 0 || indices is null)
			{
				warn(CDiagnostics.Located(path, entry.Line, $"'{entry.Key}' has no type or no color, and colours nothing"));
				continue;
			}
			foreach (ClausewitzNode part in entry.Children)
			{
				if (part.Key is null || !EntryKeys.Contains(part.Key))
				{
					warn(CDiagnostics.Located(path, part.Line,
						$"{entry.Key}: '{part.Key ?? part.Value}' is no key of a terrain colour's; passed over"));
				}
			}
			if (!indexByName.TryGetValue(type, out int category))
			{
				warn(CDiagnostics.Located(path, entry.Get("type")?.Line ?? entry.Line,
					$"{entry.Key} paints with type '{type}', which is not a category"));
				continue;
			}
			string tree = entry.GetString("tree");
			int treeLine = entry.Get("tree")?.Line ?? 0;
			// An int read as the original's %i reads it; −1 where the key is not there.
			int density = int.TryParse(entry.GetString("tree_density"), NumberStyles.Integer, CultureInfo.InvariantCulture,
				out int given) ? given : -1;
			int priority = entry.GetInt("priority", -1);
			int place = 0;
			foreach (ClausewitzNode value in indices.Children)
			{
				if (int.TryParse(value.Value, NumberStyles.Integer, CultureInfo.InvariantCulture, out int index)
					&& index >= 0 && index < categoryOfIndex.Length)
				{
					if (categoryOfIndex[index] >= 0)
					{
						// The original logs it as an attempt to use the index again (FINDINGS-mapdraw.md); the later stands here.
						warn(CDiagnostics.Located(path, value.Line,
							$"{entry.Key} uses colour index {index} again; the later entry stands"));
					}
					categoryOfIndex[index] = category;
					priorityOfIndex[index] = priority;
					treeOfIndex[index] = tree.Length == 0 ? null : tree;
					treeLineOfIndex[index] = tree.Length == 0 ? 0 : treeLine;
					treeRowOfIndex[index] = density > -1 ? density : Math.Max(0, 4 - place);
				}
				place++;
			}
		}

		if (categories.Count == 0)
		{
			warn(CDiagnostics.Located(path, block?.Line ?? 0, "declares no terrain categories"));
		}
		return new Definition(categories.ToArray(), categoryOfIndex)
		{
			TreeOfIndex = treeOfIndex,
			TreeLineOfIndex = treeLineOfIndex,
			TreeRowOfIndex = treeRowOfIndex,
			PriorityOfIndex = priorityOfIndex,
			PaletteSize = root.GetInt("terrain", 256),
		};
	}

	/// <summary>For each palette index the definition gives no terrain, how many pixels of the bitmap are painted with it.</summary>
	public static int[] CountUnknownByIndex(CBitmapFile terrain, Definition definition)
	{
		var unknown = new int[256];
		for (int stored = 0; stored < terrain.Height; stored++)
		{
			foreach (byte index in terrain.StoredRow(stored))
			{
				if (definition.CategoryOfIndex[index] < 0)
				{
					unknown[index]++;
				}
			}
		}
		return unknown;
	}

	/// <summary>
	/// The category painted at a point of the map, or -1. A point off the east or the
	/// north edge reads as palette index 0, as the original has it.
	/// </summary>
	public static int CategoryAt(CBitmapFile terrain, Definition definition, int pointX, int pointY)
	{
		int index = pointX >= 0 && pointY >= 0 && pointX < terrain.Width && pointY < terrain.Height
			? terrain.StoredRow(terrain.Height - 1 - pointY)[pointX]
			: 0;
		return definition.CategoryOfIndex[index];
	}

	/// <summary>
	/// The terrain of each province, or null where nothing is painted that the
	/// definition knows:
	///
	///     it starts as what is painted at the province's unit point;
	///     on land, the 20 x 20 pixels from ten west and ten south of its text position
	///     are gone through, and of those that are the province's own the category
	///     painted most often replaces it - the one declared first, of equals;
	///     land that came out as water takes the first category that is not water.
	/// </summary>
	/// <param name="provinceRaster"><c>[y * width + x]</c> with y counting north.</param>
	public static CTerrain?[] FindTerrain(CBitmapFile terrain, ReadOnlySpan<ushort> provinceRaster,
		Definition definition, CMapPositions positions, Func<int, bool> isSea,
		int provinceTakenAtText = ProvinceTakenAtItsText)
	{
		int width = terrain.Width;
		int height = terrain.Height;
		int provinceCount = positions.Unit.Length;
		int categoryCount = definition.Categories.Length;
		var counts = new int[Math.Max(categoryCount, 1)];
		var result = new CTerrain?[provinceCount];

		int firstLand = -1;
		for (int category = 0; category < categoryCount; category++)
		{
			if (!definition.Categories[category].IsWater)
			{
				firstLand = category;
				break;
			}
		}

		for (int id = 1; id < provinceCount; id++)
		{
			int chosen = CategoryAt(terrain, definition, positions.Unit[id].X, positions.Unit[id].Y);
			CMapPosition text = positions.Text[id];

			if (id == provinceTakenAtText)
			{
				chosen = CategoryAt(terrain, definition, text.X, text.Y);
			}
			else if (!isSea(id))
			{
				Array.Clear(counts);
				for (int pointX = text.X - Window / 2; pointX < text.X + Window / 2; pointX++)
				{
					for (int pointY = text.Y - Window / 2; pointY < text.Y + Window / 2; pointY++)
					{
						if (pointX < 0 || pointY < 0 || pointX >= width || pointY >= height || provinceRaster[pointY * width + pointX] != id)
						{
							continue;
						}
						int category = definition.CategoryOfIndex[terrain.StoredRow(height - 1 - pointY)[pointX]];
						if (category >= 0)
						{
							counts[category]++;
						}
					}
				}
				int most = 0;
				for (int category = 0; category < categoryCount; category++)
				{
					if (counts[category] > most)             // strictly more, so the first declared wins a tie
					{
						most = counts[category];
						chosen = category;
					}
				}
			}

			if (!isSea(id) && chosen >= 0 && definition.Categories[chosen].IsWater && firstLand >= 0)
			{
				chosen = firstLand;
			}
			result[id] = chosen < 0 ? null : definition.Categories[chosen];
		}
		return result;
	}
}
