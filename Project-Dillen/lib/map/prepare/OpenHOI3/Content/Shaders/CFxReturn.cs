namespace OpenHOI3.Content.Shaders;

public sealed record CFxReturn(int Line, CFxExpression? Value) : CFxStatement(Line);
