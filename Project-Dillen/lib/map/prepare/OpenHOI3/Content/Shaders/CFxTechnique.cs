using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxTechnique(int Line, string Name, IReadOnlyList<CFxPass> Passes);
