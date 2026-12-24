using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxVariable(int Line, CFxType Type, string Name, int? ArraySize, bool IsConst, bool IsStatic, string? Semantic,
	IReadOnlyDictionary<string, string> Annotations, CFxExpression? Initialiser)
{
	public bool IsParameter => !IsConst && !IsStatic;
}
