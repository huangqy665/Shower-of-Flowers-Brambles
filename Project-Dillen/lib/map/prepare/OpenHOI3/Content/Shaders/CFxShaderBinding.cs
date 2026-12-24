using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxShaderBinding(string Target, string Function, IReadOnlyList<CFxExpression> Arguments);
