namespace OpenHOI3.Content.Shaders;

public sealed record CFxFor(int Line, CFxStatement? Initialiser, CFxExpression? Condition, CFxExpression? Step, CFxStatement Body)
	: CFxStatement(Line);
