namespace OpenHOI3.Content.Shaders;

public sealed record CFxUnary(int Line, string Operator, CFxExpression Operand, bool Postfix = false) : CFxExpression(Line);
