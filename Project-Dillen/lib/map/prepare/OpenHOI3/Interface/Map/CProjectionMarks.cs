using System.Numerics;

namespace OpenHOI3.Interface.Map;

public static class CProjectionMarks
{
	public const float SeaHalfSide = 10f;

	public static readonly Vector2[] SeaCorners =
	{
		new(-SeaHalfSide, -SeaHalfSide), new(-SeaHalfSide, SeaHalfSide), new(SeaHalfSide, SeaHalfSide), new(SeaHalfSide, -SeaHalfSide),
	};

	public static readonly ushort[] SeaTriangles = { 0, 1, 2, 0, 2, 3 };
}
