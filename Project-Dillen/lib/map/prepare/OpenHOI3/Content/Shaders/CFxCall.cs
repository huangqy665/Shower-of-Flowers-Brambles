using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxCall(int Line, string Name, IReadOnlyList<CFxExpression> Arguments) : CFxExpression(Line);
