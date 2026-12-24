namespace OpenHOI3.Content.Shaders;

public sealed record CFxIf(int Line, CFxExpression Condition, CFxStatement Then, CFxStatement? Else) : CFxStatement(Line);
