using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxFunction(int Line, CFxType ReturnType, string Name, IReadOnlyList<CFxParameter> Parameters,
	string? ReturnSemantic, CFxBlock Body);
