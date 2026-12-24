using System;
using System.Collections.Generic;
using System.Numerics;
using OpenHOI3.Sim;

namespace OpenHOI3.Interface.Map;

public static class CRiverMeshes
{
	public const uint Seed = 42;

	private const float Tension = 0.7f;
	private const float Height = 0.40f;
	private const float OverLand = 0.02f;

	public static List<CRiverStrip> Build(IReadOnlyList<CRiverPiece> pieces, Func<int, int, bool> overSea, float exitFrameWidth)
	{
		var random = new CRandom(Seed);
		var strips = new List<CRiverStrip>(pieces.Count);
		foreach (CRiverPiece piece in pieces)
		{
			strips.Add(Build(piece, random, overSea, exitFrameWidth));
		}
		return strips;
	}

	public static CRiverStrip Build(CRiverPiece piece, CRandom random, Func<int, int, bool> overSea, float exitFrameWidth)
	{
		IReadOnlyList<CRiverNode> nodes = piece.Nodes;
		int count = nodes.Count;
		Vector2 Node(int nodeIndex) => new(nodes[nodeIndex].X, nodes[nodeIndex].Y);
		Vector2 Point(int nodeIndex) => nodeIndex < 0 ? 2 * Node(0) - Node(1)
			: nodeIndex >= count ? Point(count - 1) + (Point(count - 2) - Point(count - 3))
			: Node(nodeIndex);
		float Width(int nodeIndex) => nodeIndex < 0 ? 1f : nodeIndex >= count ? 2 * Width(count - 1) - Width(count - 2) : nodes[nodeIndex].Width;
		float Lift(Vector2 point) => overSea((int)(point.X - 1), (int)(point.Y - 1)) ? 0f : OverLand;

		var vertices = new List<CRiverVertex>(6 * (count - 1));
		for (int segment = 0; segment + 1 < count; segment++)
		{
			Vector2 p0 = Point(segment - 1), p1 = Point(segment), p2 = Point(segment + 1), p3 = Point(segment + 2);
			float w0 = Width(segment - 1), w1 = Width(segment), w2 = Width(segment + 1), w3 = Width(segment + 2);
			for (int step = 0; step < 3; step++)
			{
				float draw = (random.Next() & 0x7FFFFFFF) / 2147483648f;
				if (segment >= 1 && step == 0)
				{
					CRiverVertex plus = vertices[^2], minus = vertices[^1];
					vertices.Add(plus with { Body = new Vector2(1, 0.25f), Flow = new Vector2(1, vertices.Count / 3f) });
					vertices.Add(minus with { Body = new Vector2(0, 0.25f), Flow = new Vector2(0, vertices.Count / 3f) });
					continue;
				}
				float amount = step / 2f;
				Vector2 centre = Spline(p0, p1, p2, p3, amount);
				Vector2 ahead = Spline(p0, p1, p2, p3, (step + 1) / 2f);
				Vector2 along = Unit(ahead - centre);
				Vector2 across = Unit(new Vector2(-along.Y, along.X));
				float width = Weight(w0, w1, w2, w3, amount);
				float half = (0.1f * width + 0.15f + 0.1f * draw) / 2;
				float textureRow = step / 8f + (segment == 0 ? 0 : 0.25f);
				float centreLift = Lift(centre);
				Vector2 plusAt = centre + across * half, minusAt = centre - across * half;
				vertices.Add(new CRiverVertex(new Vector3(plusAt.X, Height + Math.Max(Lift(plusAt), centreLift), plusAt.Y),
					new Vector2(1, textureRow), new Vector2(1, vertices.Count / 3f)));
				vertices.Add(new CRiverVertex(new Vector3(minusAt.X, Height + Math.Max(Lift(minusAt), centreLift), minusAt.Y),
					new Vector2(0, textureRow), new Vector2(0, vertices.Count / 3f)));
			}
		}
		return new CRiverStrip(vertices, piece.ExitFrame < 0 || vertices.Count < 2 ? null : Exit(vertices, piece.ExitFrame, exitFrameWidth));
	}

	private static CRiverVertex[] Exit(List<CRiverVertex> vertices, int frame, float frameWidth)
	{
		Vector3 plus = vertices[^2].Position, minus = vertices[^1].Position;
		Vector3 middle = (plus + minus) / 2;
		Vector3 across = plus - minus;
		Vector3 on = 3 * Vector3.Normalize(new Vector3(across.Z, 0, -across.X));
		float near = (frame + 1) * frameWidth, far = frame * frameWidth;
		int flowOffset = vertices.Count;
		return new[]
		{
			new CRiverVertex(middle + across, new Vector2(near, 0), new Vector2(1, flowOffset)),
			new CRiverVertex(middle - across, new Vector2(far, 0), new Vector2(0, flowOffset + 1)),
			new CRiverVertex(middle + across + on, new Vector2(near, 1), new Vector2(1, flowOffset + 2)),
			new CRiverVertex(middle - across + on, new Vector2(far, 1), new Vector2(0, flowOffset + 3)),
		};
	}

	private static Vector2 Unit(Vector2 direction)
	{
		float length = direction.Length();
		return length > 0 ? direction / length : Vector2.Zero;
	}

	private static Vector2 Spline(Vector2 p0, Vector2 p1, Vector2 p2, Vector2 p3, float amount)
	{
		(float weight0, float weight1, float weight2, float weight3) = Weights(amount);
		return weight0 * p0 + weight1 * p1 + weight2 * p2 + weight3 * p3;
	}

	private static float Weight(float w0, float w1, float w2, float w3, float amount)
	{
		(float weight0, float weight1, float weight2, float weight3) = Weights(amount);
		return weight0 * w0 + weight1 * w1 + weight2 * w2 + weight3 * w3;
	}

	private static (float, float, float, float) Weights(float amount)
	{
		float t2 = amount * amount, t3 = t2 * amount;
		return (-Tension * t3 + 2 * Tension * t2 - Tension * amount,
			(2 - Tension) * t3 + (Tension - 3) * t2 + 1,
			(Tension - 2) * t3 + (3 - 2 * Tension) * t2 + Tension * amount,
			Tension * t3 - Tension * t2);
	}
}
