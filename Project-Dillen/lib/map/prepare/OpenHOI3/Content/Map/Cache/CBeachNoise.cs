using System;

namespace OpenHOI3.Content.Map.Cache;

/// <summary>
/// The noise a beach is wobbled by: Perlin's reference noise, its tables drawn from the C runtime's <c>rand</c>, summed over five
/// octaves as Musgrave's fractal Brownian motion. Every step is the original's, in single precision stored after double arithmetic,
/// so that a beach comes out to the bit. The tables hang on how many times <c>rand</c> had been called before the first beach of the
/// process, which is no property of the map. See <c>docs/mechanics/mapcache.md</c>, section 8.
/// </summary>
public sealed class CBeachNoise
{
	/// <summary>
	/// *Ours*: the calls of <c>rand</c> before the tables are drawn. The original's count varies from one run to the next and has no
	/// right value for a map it has not built; 292 is the one that made Their Finest Hour's shipped cache, so that map comes out whole.
	/// </summary>
	public const int DefaultCallsBefore = 292;

	private const int TableSize = 256;
	private const int Mask = 255;
	private const float Offset = 4096f;
	private const int Octaves = 5;
	private const double Inverse = 0.00390625;

	private static readonly double H = (double)0.3f;
	private static readonly double Lacunarity = (double)0.4f;

	private readonly int[] _permutation = new int[TableSize * 2 + 2];
	private readonly float[,] _gradients = new float[TableSize * 2 + 2, 3];
	private readonly double[] _exponents = new double[Octaves + 1];

	public CBeachNoise(int callsBefore = DefaultCallsBefore)
	{
		uint state = 1;
		for (int itemIndex = 0; itemIndex < callsBefore; itemIndex++)
		{
			Next(ref state);
		}
		for (int itemIndex = 0; itemIndex < TableSize; itemIndex++)
		{
			_permutation[itemIndex] = itemIndex;
			// The one and two dimensional tables' draws, which nothing here reads.
			Next(ref state);
			Next(ref state);
			Next(ref state);
			for (int axis = 0; axis < 3; axis++)
			{
				_gradients[itemIndex, axis] = (float)((double)(float)((Next(ref state) & 511) - 256) * Inverse);
			}
		}
		for (int itemIndex = TableSize - 1; itemIndex > 0; itemIndex--)
		{
			int kept = _permutation[itemIndex];
			int otherIndex = Next(ref state) & Mask;
			_permutation[itemIndex] = _permutation[otherIndex];
			_permutation[otherIndex] = kept;
		}
		for (int itemIndex = 0; itemIndex < TableSize + 2; itemIndex++)
		{
			_permutation[TableSize + itemIndex] = _permutation[itemIndex];
			for (int axis = 0; axis < 3; axis++)
			{
				_gradients[TableSize + itemIndex, axis] = _gradients[itemIndex, axis];
			}
		}
		double frequency = 1.0;
		for (int itemIndex = 0; itemIndex <= Octaves; itemIndex++)
		{
			_exponents[itemIndex] = Math.Pow(frequency, -H);
			frequency *= Lacunarity;
		}
	}

	/// <summary>The C runtime's <c>rand</c>: fifteen bits of a linear congruence.</summary>
	public static int Next(ref uint state)
	{
		state = unchecked(state * 214013 + 2531011);
		return (int)(state >> 16 & 0x7FFF);
	}

	/// <summary>How far a point of the beach is moved: the noise's size, halved until it is at most a half.</summary>
	public float Displacement(float pointX, float pointY)
	{
		float value = (float)Fractal(pointX, pointY);
		if (value < 0f)
		{
			value = (float)((double)value * -1.0);
		}
		while (value > 0.5f)
		{
			value = (float)((double)value * 0.5);
		}
		return value;
	}

	private double Fractal(float pointX, float pointY)
	{
		float pointZ = 0f;
		double value = 0.0;
		float lacunarity = (float)Lacunarity;
		for (int itemIndex = 0; itemIndex < Octaves; itemIndex++)
		{
			float noise = Noise(pointX, pointY, pointZ);
			pointX = (float)((double)pointX * (double)lacunarity);
			pointY = (float)((double)pointY * (double)lacunarity);
			pointZ = (float)((double)pointZ * (double)lacunarity);
			value = (double)noise * _exponents[itemIndex] + value;
		}
		return value < -5.0 ? 0.0 : value;
	}

	private static void Setup(float coordinate, out int b0, out int b1, out float r0, out float r1)
	{
		float factor = (float)((double)coordinate + (double)Offset);
		int whole = (int)factor;
		b0 = whole & Mask;
		b1 = (b0 + 1) & Mask;
		r0 = (float)((double)factor - (double)(float)whole);
		r1 = (float)((double)r0 - 1.0);
	}

	private static float Curve(float factor)
	{
		double upperBlend = factor;
		return (float)((3.0 - upperBlend * 2.0) * (upperBlend * upperBlend));
	}

	private static float Lerp(float factor, float first, float second)
	{
		return (float)(((double)second - (double)first) * (double)factor + (double)first);
	}

	private float At(int index, float pointX, float pointY, float pointZ)
	{
		return (float)(((double)_gradients[index, 1] * (double)pointY + (double)_gradients[index, 0] * (double)pointX) + (double)_gradients[index, 2] * (double)pointZ);
	}

	private float Noise(float pointX, float pointY, float pointZ)
	{
		Setup(pointX, out int bx0, out int bx1, out float rx0, out float rx1);
		Setup(pointY, out int by0, out int by1, out float ry0, out float ry1);
		Setup(pointZ, out int bz0, out int bz1, out float rz0, out float rz1);
		int itemIndex = _permutation[bx0];
		int otherIndex = _permutation[bx1];
		int b00 = _permutation[itemIndex + by0];
		int b10 = _permutation[otherIndex + by0];
		int b01 = _permutation[itemIndex + by1];
		int b11 = _permutation[otherIndex + by1];
		float factor = Curve(rx0);
		float sy = Curve(ry0);
		float sz = Curve(rz0);
		float first = Lerp(factor, At(b00 + bz0, rx0, ry0, rz0), At(b10 + bz0, rx1, ry0, rz0));
		float second = Lerp(factor, At(b01 + bz0, rx0, ry1, rz0), At(b11 + bz0, rx1, ry1, rz0));
		float lowerBlend = Lerp(sy, first, second);
		first = Lerp(factor, At(b00 + bz1, rx0, ry0, rz1), At(b10 + bz1, rx1, ry0, rz1));
		second = Lerp(factor, At(b01 + bz1, rx0, ry1, rz1), At(b11 + bz1, rx1, ry1, rz1));
		float upperBlend = Lerp(sy, first, second);
		return Lerp(sz, lowerBlend, upperBlend);
	}
}
