using System;
using System.Collections.Generic;

namespace OpenHOI3.Interface.Map;

public static class CRiverTracer
{
	public const byte Source = 0;
	public const byte Junction = 1;
	public const byte FirstRiver = 2;
	public const byte FirstExit = 12;
	public const byte LastRiver = 22;

	private static readonly (int Dx, int Dy)[] Directions = { (1, 0), (-1, 0), (0, 1), (0, -1) };

	public static byte[] Raster(Content.Map.CBitmapFile rivers) => rivers.NorthRaster();

	public static List<CRiverPiece> Trace(byte[] raster, int width, int height, IEnumerable<(int X, int Y)> sources,
		Func<int, int, bool> isWater, Action<string>? problem = null)
	{
		var pieces = new List<CRiverPiece>();
		var visited = new HashSet<long>();
		int At(int column, int row) => column >= 0 && row >= 0 && column < width && row < height ? raster[row * width + column] : 255;
		long Key(int column, int row) => (long)row * width + column;
		foreach ((int sx, int sy) in sources)
		{
			visited.Add(Key(sx, sy));
			var nodes = new List<CRiverNode> { new(sx, sy, 1, true) };
			int exit = -1;
			int column = sx, row = sy;
			int last = -1;
			int steps = 0;
			int limit = width * height;
			while (true)
			{
				int taken = -1;
				for (int direction = 0; direction < 4; direction++)
				{
					if (last >= 0 && direction == (last ^ 1))
					{
						continue;
					}
					int nx = column + Directions[direction].Dx, ny = row + Directions[direction].Dy;
					int value = At(nx, ny);
					if (value < FirstRiver || value > LastRiver)
					{
						continue;
					}
					if (value >= FirstExit)
					{
						exit = value - FirstExit;
					}
					bool stops = isWater(nx, ny);
					if (direction >= 2 && last is 0 or 1 && !stops)
					{
						nodes.RemoveAt(nodes.Count - 1);
					}
					nodes.Add(new CRiverNode(nx, ny, value - FirstRiver, false));
					visited.Add(Key(nx, ny));
					column = nx;
					row = ny;
					last = direction;
					taken = stops ? 2 : 1;
					break;
				}
				if (taken == 2)
				{
					break;
				}
				if (taken == 1)
				{
					if (++steps > limit)
					{
						problem?.Invoke($"rivers: the river from ({sx}, {sy}) goes round in a loop at ({column}, {row}); it is cut there");
						break;
					}
					continue;
				}
				for (int direction = 0; direction < 4; direction++)
				{
					int jx = column + Directions[direction].Dx, jy = row + Directions[direction].Dy;
					if (At(jx, jy) != Junction || !visited.Add(Key(jx, jy)))
					{
						continue;
					}
					CRiverNode end = nodes[^1];
					nodes.Add(new CRiverNode(jx, jy, end.Width, end.IsSource));
					nodes.Add(new CRiverNode(jx + Directions[direction].Dx, jy + Directions[direction].Dy, end.Width, end.IsSource));
					last = -1;
					if (direction == 1)
					{
						column--;
					}
					else if (direction == 2)
					{
						row++;
					}
				}
				break;
			}
			if (exit != -1 && nodes.Count > 2)
			{
				nodes.RemoveRange(nodes.Count - 2, 2);
			}
			if (last >= 0)
			{
				CRiverNode end = nodes[^1];
				nodes.Add(end with { X = end.X + Directions[last].Dx, Y = end.Y + Directions[last].Dy });
			}
			if (nodes.Count >= 2)
			{
				pieces.Add(new CRiverPiece(nodes, exit));
			}
		}
		return pieces;
	}
}
