using System.Collections.Generic;

namespace OpenHOI3.Interface.Map;

public sealed class CRiverStrip
{
	public CRiverStrip(IReadOnlyList<CRiverVertex> vertices, IReadOnlyList<CRiverVertex>? exit)
	{
		Vertices = vertices;
		Exit = exit;
	}

	public IReadOnlyList<CRiverVertex> Vertices { get; }

	public IReadOnlyList<CRiverVertex>? Exit { get; }

	public static IEnumerable<int> StripTriangles(int count)
	{
		for (int index = 0; index + 2 < count; index++)
		{
			yield return index;
			yield return index + 1;
			yield return index + 2;
		}
	}
}
