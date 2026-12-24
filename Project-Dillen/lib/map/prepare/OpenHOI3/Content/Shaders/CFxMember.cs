namespace OpenHOI3.Content.Shaders;

public sealed record CFxMember(int Line, CFxExpression Target, string Member) : CFxExpression(Line);
