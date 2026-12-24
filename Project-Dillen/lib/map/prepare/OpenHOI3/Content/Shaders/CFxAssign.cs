namespace OpenHOI3.Content.Shaders;

public sealed record CFxAssign(int Line, string Operator, CFxExpression Target, CFxExpression Value) : CFxExpression(Line);
