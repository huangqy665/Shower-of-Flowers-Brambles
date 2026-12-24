namespace OpenHOI3.Content.Shaders;

public sealed record CFxCast(int Line, CFxType Type, CFxExpression Operand) : CFxExpression(Line);
