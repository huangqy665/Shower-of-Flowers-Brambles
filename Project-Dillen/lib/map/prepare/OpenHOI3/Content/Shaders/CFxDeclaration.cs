using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxDeclaration(int Line, CFxType Type, bool IsConst, IReadOnlyList<CFxDeclarator> Names) : CFxStatement(Line);
