using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxSampler(int Line, CFxType Type, string Name, string? Texture, IReadOnlyDictionary<string, string> States);
