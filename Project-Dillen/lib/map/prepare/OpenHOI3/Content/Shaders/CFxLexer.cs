using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public static class CFxLexer
{
	private static readonly string[] TwoCharacter =
	{
		"==", "!=", "<=", ">=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=", "%=", "<<", ">>",
	};

	public static List<CFxToken> Tokenise(string text)
	{
		var tokens = new List<CFxToken>();
		int line = 1;
		int cursor = 0;
		while (cursor < text.Length)
		{
			char character = text[cursor];
			if (character == '\n')
			{
				line++;
				cursor++;
				continue;
			}
			if (char.IsWhiteSpace(character))
			{
				cursor++;
				continue;
			}
			int start = cursor;
			if (char.IsLetter(character) || character == '_')
			{
				while (cursor < text.Length && (char.IsLetterOrDigit(text[cursor]) || text[cursor] == '_'))
				{
					cursor++;
				}
				tokens.Add(new CFxToken(EFxTokenKind.Identifier, text[start..cursor], line));
				continue;
			}
			if (char.IsDigit(character) || character == '.' && cursor + 1 < text.Length && char.IsDigit(text[cursor + 1]))
			{
				cursor = Number(text, cursor);
				tokens.Add(new CFxToken(EFxTokenKind.Number, text[start..cursor], line));
				continue;
			}
			if (character == '"')
			{
				int end = text.IndexOf('"', cursor + 1);
				end = end < 0 ? text.Length : end;
				tokens.Add(new CFxToken(EFxTokenKind.String, text[(cursor + 1)..end], line));
				cursor = end + 1;
				continue;
			}
			string pair = cursor + 1 < text.Length ? text.Substring(cursor, 2) : "";
			if (System.Array.IndexOf(TwoCharacter, pair) >= 0)
			{
				tokens.Add(new CFxToken(EFxTokenKind.Symbol, pair, line));
				cursor += 2;
				continue;
			}
			tokens.Add(new CFxToken(EFxTokenKind.Symbol, character.ToString(), line));
			cursor++;
		}
		tokens.Add(new CFxToken(EFxTokenKind.End, "", line));
		return tokens;
	}

	private static int Number(string text, int cursor)
	{
		if (text[cursor] == '0' && cursor + 1 < text.Length && (text[cursor + 1] is 'x' or 'X'))
		{
			cursor += 2;
			while (cursor < text.Length && System.Uri.IsHexDigit(text[cursor]))
			{
				cursor++;
			}
			return cursor;
		}
		while (cursor < text.Length && (char.IsDigit(text[cursor]) || text[cursor] == '.'))
		{
			cursor++;
		}
		if (cursor < text.Length && (text[cursor] is 'e' or 'E'))
		{
			int exponent = cursor + 1;
			if (exponent < text.Length && (text[exponent] is '+' or '-'))
			{
				exponent++;
			}
			if (exponent < text.Length && char.IsDigit(text[exponent]))
			{
				cursor = exponent;
				while (cursor < text.Length && char.IsDigit(text[cursor]))
				{
					cursor++;
				}
			}
		}
		while (cursor < text.Length && (text[cursor] is 'f' or 'F' or 'h' or 'H' or 'u' or 'U' or 'l' or 'L'))
		{
			cursor++;
		}
		return cursor;
	}
}
