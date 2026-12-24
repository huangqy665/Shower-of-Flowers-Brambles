namespace OpenHOI3.Content.Shaders;

public readonly record struct CFxToken(EFxTokenKind Kind, string Text, int Line)
{
	public bool Is(string text) => Kind is EFxTokenKind.Symbol or EFxTokenKind.Identifier && Text == text;
}
