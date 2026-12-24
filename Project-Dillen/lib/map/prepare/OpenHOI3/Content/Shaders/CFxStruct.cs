using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxStruct(int Line, string Name, IReadOnlyList<CFxField> Fields);
