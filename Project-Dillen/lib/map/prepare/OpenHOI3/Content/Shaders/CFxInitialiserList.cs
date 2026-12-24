using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxInitialiserList(int Line, IReadOnlyList<CFxExpression> Items) : CFxExpression(Line);
