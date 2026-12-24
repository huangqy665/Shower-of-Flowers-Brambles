using System.Collections.Generic;

namespace OpenHOI3.Interface.Map;

public sealed class CRiverPiece
{
	public CRiverPiece(IReadOnlyList<CRiverNode> nodes, int exitFrame)
	{
		Nodes = nodes;
		ExitFrame = exitFrame;
	}

	public IReadOnlyList<CRiverNode> Nodes { get; }

	public int ExitFrame { get; }
}
