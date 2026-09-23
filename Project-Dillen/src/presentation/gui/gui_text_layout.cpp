#include "gui_text_layout.hpp"

#include <algorithm>
#include <cmath>

namespace dillen::presentation::gui {

namespace {

std::uint8_t Channel(float value)
{
	const float clamped = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
	return static_cast<std::uint8_t>(std::lround(clamped * 255.0f));
}

std::uint32_t Colour(float red, float green, float blue, float alpha)
{
	return static_cast<std::uint32_t>(Channel(red))
		| (static_cast<std::uint32_t>(Channel(green)) << 8)
		| (static_cast<std::uint32_t>(Channel(blue)) << 16)
		| (static_cast<std::uint32_t>(Channel(alpha)) << 24);
}

GuiTextAnchor AnchorOf(GuiTextAlignment alignment)
{
	switch (alignment)
	{
	case GuiTextAlignment::Center:
		return GuiTextAnchor::Center;
	case GuiTextAlignment::Right:
		return GuiTextAnchor::Right;
	case GuiTextAlignment::Left:
	default:
		return GuiTextAnchor::Left;
	}
}

}

char32_t DecodeGuiUtf8(const std::string& text, std::size_t& cursor)
{
	if (cursor >= text.size())
	{
		return 0;
	}
	const auto byte = [&](std::size_t at)
	{
		return static_cast<unsigned char>(text[at]);
	};
	const unsigned char lead = byte(cursor);
	if (lead < 0x80u)
	{
		++cursor;
		return lead;
	}
	std::size_t length = 0;
	char32_t value = 0;
	if ((lead & 0xE0u) == 0xC0u)
	{
		length = 2;
		value = lead & 0x1Fu;
	}
	else if ((lead & 0xF0u) == 0xE0u)
	{
		length = 3;
		value = lead & 0x0Fu;
	}
	else if ((lead & 0xF8u) == 0xF0u)
	{
		length = 4;
		value = lead & 0x07u;
	}
	else
	{
		// A continuation byte or an invalid lead. One byte, one replacement --
		// never zero, or a malformed string loops forever.
		++cursor;
		return 0xFFFD;
	}
	if (cursor + length > text.size())
	{
		++cursor;
		return 0xFFFD;
	}
	for (std::size_t at = 1; at < length; ++at)
	{
		const unsigned char continuation = byte(cursor + at);
		if ((continuation & 0xC0u) != 0x80u)
		{
			++cursor;
			return 0xFFFD;
		}
		value = (value << 6) | (continuation & 0x3Fu);
	}
	cursor += length;
	return value;
}

std::int32_t MeasureGuiText(
	const std::string& text,
	std::string_view face,
	const GuiFontSource& source
)
{
	if (!source.glyph)
	{
		return 0;
	}
	std::int32_t width = 0;
	std::size_t cursor = 0;
	while (cursor < text.size())
	{
		const char32_t codepoint = DecodeGuiUtf8(text, cursor);
		if (const GuiGlyphBox* glyph = source.glyph(face, codepoint))
		{
			width += glyph->advance;
		}
	}
	return width;
}

std::vector<GuiDrawQuad> BuildGuiTextQuads(
	const std::vector<GuiTextCommand>& commands,
	const GuiInterpreter& interpreter,
	const GuiFontSource& source,
	GuiTextLayoutReport& report
)
{
	report = {};
	std::vector<GuiDrawQuad> output;
	if (!source.face || !source.glyph)
	{
		report.unresolvedFont = commands.size();
		return output;
	}

	for (const GuiTextCommand& command : commands)
	{
		if (command.text.empty() || command.definition == nullptr)
		{
			continue;
		}

		// The widget names a STYLE. The corpus's bitmapfont table maps it to a
		// face and a default colour; a style the table does not declare is
		// passed through as a face name, because plenty of widgets name a
		// baked face directly.
		std::string style = command.font;
		GuiRgbaColor colour{
			command.color[0], command.color[1], command.color[2], 1.0f};
		// Two tables, tried in that order.
		//
		// The corpus declares both, and a widget may name either: Arial12
		// (671 uses) is a bitmap style resolving to the baked face
		// Arial14chi, while Arial12_headline (110 uses) is a system family at
		// a pixel height. A few names -- `impact` -- appear in both, and the
		// bitmap table wins, because a baked face is what the original drew
		// when it had one.
		if (const BitmapFontResource* declared =
				interpreter.FindBitmapFont(style))
		{
			style = declared->fontName;
			colour = declared->color;
		}
		else if (const OutlineFontResource* outline =
				interpreter.FindOutlineFont(style))
		{
			style = outline->fontName;
			colour = outline->color;
		}

		std::string face;
		GuiFontFace metrics;
		if (!source.face(style, face, metrics) || metrics.lineHeight <= 0)
		{
			// Skipped, not substituted. A caption drawn in whatever font
			// happened to be loaded looks like a design choice; a missing one
			// looks like what it is.
			++report.unresolvedFont;
			continue;
		}
		if (command.wrap)
		{
			++report.wrapped;
		}

		// `borderSize` insets the text from the box on every side. A
		// thousand text boxes in the corpus declare one; before it was read,
		// every caption sat flush against its own frame. Clamped so a border
		// wider than the box leaves a zero-width area rather than a negative
		// one that would push the text back out the other side.
		const GuiRect area{
			command.rect.x + command.definition->textBorderX,
			command.rect.y + command.definition->textBorderY,
			std::max(0,
				command.rect.width - 2 * command.definition->textBorderX),
			std::max(0,
				command.rect.height - 2 * command.definition->textBorderY)
		};

		const std::int32_t width =
			MeasureGuiText(command.text, face, source);
		std::int32_t penX = area.x;
		switch (AnchorOf(command.alignment))
		{
		case GuiTextAnchor::Center:
			penX += (area.width - width) / 2;
			break;
		case GuiTextAnchor::Right:
			penX += area.width - width;
			break;
		case GuiTextAnchor::Left:
		default:
			break;
		}
		// Vertically centred on the line box, then the baseline is the
		// ascender below that. Doing it in that order is what makes two
		// strings in the same rect share a baseline even when one of them
		// happens to have no tall glyphs.
		const std::int32_t lineTop =
			area.y + (area.height - metrics.lineHeight) / 2;
		const std::int32_t baseline = lineTop + metrics.ascender;

		const std::uint32_t packed =
			Colour(colour.r, colour.g, colour.b, colour.a);

		std::size_t cursor = 0;
		while (cursor < command.text.size())
		{
			const char32_t codepoint = DecodeGuiUtf8(command.text, cursor);
			const GuiGlyphBox* glyph = source.glyph(face, codepoint);
			if (glyph == nullptr)
			{
				++report.missingGlyphs;
				continue;
			}
			if (glyph->width != 0 && glyph->height != 0)
			{
				GuiDrawQuad quad;
				quad.destination = {
					static_cast<int>(penX + glyph->bearingX),
					static_cast<int>(baseline - glyph->bearingY),
					static_cast<int>(glyph->width),
					static_cast<int>(glyph->height)
				};
				quad.source = {
					static_cast<int>(glyph->atlasX),
					static_cast<int>(glyph->atlasY),
					static_cast<int>(glyph->width),
					static_cast<int>(glyph->height)
				};
				// The face, not the style: two styles sharing a face share a
				// texture and therefore a batch.
				quad.texture = face;
				quad.colour = packed;
				quad.zOrder = command.zOrder;
				output.push_back(std::move(quad));
				++report.quads;
			}
			penX += glyph->advance;
		}
	}
	return output;
}

}
