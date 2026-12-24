namespace OpenHOI3.Content.Shaders;

public sealed record CFxLiteral(int Line, string Text) : CFxExpression(Line);
