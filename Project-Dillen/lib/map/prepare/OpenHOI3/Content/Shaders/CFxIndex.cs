namespace OpenHOI3.Content.Shaders;

public sealed record CFxIndex(int Line, CFxExpression Target, CFxExpression Index) : CFxExpression(Line);
