namespace OpenHOI3.Content.Shaders;

public sealed record CFxConditional(int Line, CFxExpression Condition, CFxExpression WhenTrue, CFxExpression WhenFalse)
	: CFxExpression(Line);
