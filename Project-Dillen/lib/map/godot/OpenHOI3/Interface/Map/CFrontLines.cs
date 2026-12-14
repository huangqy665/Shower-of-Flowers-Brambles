using System;
using System.Collections.Generic;
using System.Numerics;

namespace OpenHOI3.Interface.Map;

/// <summary>OpenHOI3 front-line strip geometry. Dillen supplies the world-owned polyline.</summary>
public static class CFrontLines
{
	private const float HalfWidth = 3f;
	public sealed record CStrip(Vector2[] Positions, Vector2[] Uvs, ushort[] Indices);
	public static CStrip FromPolyline(List<Vector2> points) => Strip(CutCorners(Relax(points)));
	private static Vector2 Unit(Vector2 v)
	{
		float length = v.Length();
		return length > 0f ? v / length : Vector2.Zero;
	}

	/// <summary>Two passes, the corners eased by the change of direction there, the two points at each end left alone.</summary>
	public static List<Vector2> Relax(List<Vector2> points)
	{
		int count = points.Count;
		if (count <= 4)
		{
			return points;
		}
		foreach (float factor in new[] { 1f, 0.5f })
		{
			var directions = new Vector2[count - 1];
			for (int i = 0; i < count - 1; i++)
			{
				directions[i] = Unit(points[i + 1] - points[i]);
			}
			for (int i = 2; i <= count - 3; i++)
			{
				points[i] += (directions[i] - directions[i - 1]) * factor;
			}
		}
		return points;
	}

	/// <summary>One round of corner cutting: every point but the ends becomes two, a quarter of the way along each side of it.</summary>
	public static List<Vector2> CutCorners(List<Vector2> points)
	{
		var cut = new List<Vector2>(2 * points.Count - 2) { points[0] };
		for (int i = 1; i + 1 < points.Count; i++)
		{
			cut.Add(points[i - 1] * 0.25f + points[i] * 0.75f);
			cut.Add(points[i] * 0.75f + points[i + 1] * 0.25f);
		}
		cut.Add(points[^1]);
		return cut;
	}

	/// <summary>A strip six wide: two vertices a point, across by the line's turning and along by the distance so far.</summary>
	public static CStrip Strip(List<Vector2> points)
	{
		int count = points.Count;
		var positions = new Vector2[count * 2];
		var uvs = new Vector2[count * 2];
		var indices = new ushort[(count - 1) * 6];
		float along = 0f;
		Vector2 Normal(int segment)
		{
			Vector2 side = points[segment + 1] - points[segment];
			return Unit(new Vector2(-side.Y, side.X));
		}
		for (int i = 0; i < count; i++)
		{
			Vector2 miter = i == count - 1 ? Normal(count - 2) : Unit(Normal(Math.Max(i - 1, 0)) + Normal(i));
			positions[2 * i] = points[i] + miter * HalfWidth;
			uvs[2 * i] = new Vector2(along, 0f);
			positions[2 * i + 1] = points[i] - miter * HalfWidth;
			uvs[2 * i + 1] = new Vector2(along, 1f);
			if (i < count - 1)
			{
				along += (points[i + 1] - points[i]).Length();
				int at = 2 * i;
				int index = 6 * i;
				indices[index] = (ushort)at;
				indices[index + 1] = (ushort)(at + 1);
				indices[index + 2] = (ushort)(at + 2);
				indices[index + 3] = (ushort)(at + 1);
				indices[index + 4] = (ushort)(at + 3);
				indices[index + 5] = (ushort)(at + 2);
			}
		}
		return new CStrip(positions, uvs, indices);
	}
}
