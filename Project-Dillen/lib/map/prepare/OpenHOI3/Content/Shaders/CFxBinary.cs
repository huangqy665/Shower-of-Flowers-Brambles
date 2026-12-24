namespace OpenHOI3.Content.Shaders;

public sealed record CFxBinary(int Line, string Operator, CFxExpression Left, CFxExpression Right) : CFxExpression(Line);
