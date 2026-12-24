using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxPass(string Name, IReadOnlyList<CFxPassState> States, CFxShaderBinding? Vertex, CFxShaderBinding? Pixel);
