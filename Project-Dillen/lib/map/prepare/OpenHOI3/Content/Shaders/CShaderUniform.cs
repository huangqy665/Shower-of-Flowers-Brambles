using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CShaderUniform(string FxName, string Name, CFxType FxType, string Type, int? ArraySize, string? Semantic,
	IReadOnlyDictionary<string, string> Annotations, bool Shared = false);
