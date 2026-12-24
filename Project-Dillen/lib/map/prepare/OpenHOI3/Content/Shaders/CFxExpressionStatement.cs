namespace OpenHOI3.Content.Shaders;

public sealed record CFxExpressionStatement(int Line, CFxExpression Expression) : CFxStatement(Line);
