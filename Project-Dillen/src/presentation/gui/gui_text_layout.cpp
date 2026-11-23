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

struct TextGlyph
{
	const GuiGlyphBox* box = nullptr;
	std::int32_t advance = 0;
	bool whitespace = false;
	bool newline = false;
	std::uint32_t colour = 0;
};

struct TextLine
{
	std::size_t begin = 0;
	std::size_t end = 0;
	std::int32_t width = 0;
};

std::vector<TextLine> BreakLines(const std::vector<TextGlyph>& glyphs, int width, bool wrap)
{
	std::vector<TextLine> lines;
	std::size_t begin = 0;
	while (begin <= glyphs.size())
	{
		std::size_t paragraphEnd = begin;
		while (paragraphEnd < glyphs.size() && !glyphs[paragraphEnd].newline) ++paragraphEnd;
		if (begin == paragraphEnd) lines.push_back({begin, begin, 0});
		while (begin < paragraphEnd)
		{
			std::size_t end = begin;
			std::size_t lastBreak = begin;
			std::int32_t measured = 0;
			while (end < paragraphEnd)
			{
				if (wrap && end > begin && measured + glyphs[end].advance > width) break;
				if (glyphs[end].whitespace) lastBreak = end;
				measured += glyphs[end].advance;
				++end;
			}
			if (wrap && end < paragraphEnd && lastBreak > begin) end = lastBreak;
			std::size_t visibleEnd = end;
			if (wrap) while (visibleEnd > begin && glyphs[visibleEnd - 1].whitespace) --visibleEnd;
			measured = 0;
			for (std::size_t index = begin; index < visibleEnd; ++index) measured += glyphs[index].advance;
			lines.push_back({begin, visibleEnd, measured});
			begin = end;
			if (wrap) while (begin < paragraphEnd && glyphs[begin].whitespace) ++begin;
		}
		if (paragraphEnd == glyphs.size()) break;
		begin = paragraphEnd + 1;
	}
	return lines;
}

GuiRect Intersect(const GuiRect& first, const GuiRect& second)
{
	const int left = std::max(first.x, second.x);
	const int top = std::max(first.y, second.y);
	return {left, top, std::max(0, std::min(first.x + first.width, second.x + second.width) - left),
		std::max(0, std::min(first.y + first.height, second.y + second.height) - top)};
}

bool ConsumeColorControl(const std::string& text, std::size_t& cursor,
	const std::unordered_map<char, GuiRgbaColor>& colorOverrides, char& code)
{
	if (cursor >= text.size() || colorOverrides.empty()) return false;
	auto end = cursor;
	const auto codepoint = DecodeGuiUtf8(text, end);
	char candidate = 0;
	if (codepoint == U'\u00A7')
	{
		if (end >= text.size()) return false;
		const auto marker = DecodeGuiUtf8(text, end);
		if (marker < U'!' || marker > U'~') return false;
		candidate = static_cast<char>(marker);
	}
	else
	{
		switch (codepoint)
		{
		case U'\uE708': candidate = 'B'; break;
		case U'\uE70D': candidate = 'G'; break;
		case U'\uE718': candidate = 'R'; break;
		case U'\uE71D': candidate = 'W'; break;
		case U'\uE71F': candidate = 'Y'; break;
		case U'\uE728': candidate = 'b'; break;
		case U'\uE72D': candidate = 'g'; break;
		case U'\uE738': candidate = 'r'; break;
		default: return false;
		}
	}
	if (colorOverrides.find(candidate) == colorOverrides.end()) return false;
	cursor = end;
	code = candidate;
	return true;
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

namespace {

std::string VisibleGuiText(const std::string& text,
	const std::unordered_map<char, GuiRgbaColor>& colorOverrides)
{
	std::string visible;
	visible.reserve(text.size());
	for (std::size_t cursor = 0; cursor < text.size();)
	{
		char code = 0;
		if (ConsumeColorControl(text, cursor, colorOverrides, code)) continue;
		const auto begin = cursor;
		DecodeGuiUtf8(text, cursor);
		visible.append(text, begin, cursor - begin);
	}
	return visible;
}

}

std::string GuiTextGlyphRepertoire(std::string_view text, const GuiInterpreter& interpreter)
{
	std::unordered_map<char, GuiRgbaColor> colorOverrides;
	for (const auto& font : interpreter.BitmapFonts())
		for (const auto& entry : font.second.colorOverrides) colorOverrides.emplace(entry);
	return VisibleGuiText(std::string(text), colorOverrides);
}

std::int32_t MeasureGuiText(
	const std::string& text,
	std::string_view face,
	const GuiFontSource& source,
	const std::unordered_map<char, GuiRgbaColor>& colorOverrides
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
		char code = 0;
		if (ConsumeColorControl(text, cursor, colorOverrides, code)) continue;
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
    if ((!source.face && !source.outlineFace) || !source.glyph)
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
		const BitmapFontResource* bitmapDeclaration = nullptr;
		const OutlineFontResource* outlineDeclaration = nullptr;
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
			bitmapDeclaration = declared;
			style = declared->fontName;
			colour = declared->color;
		}
		else if (const OutlineFontResource* outline =
				interpreter.FindOutlineFont(style))
		{
			style = outline->fontName;
			colour = outline->color;
			outlineDeclaration = outline;
		}

		std::string face;
		GuiFontFace metrics;
        const bool resolved = outlineDeclaration && source.outlineFace
            ? source.outlineFace(*outlineDeclaration, face, metrics)
            : source.face && source.face(style, face, metrics);
		if (!resolved || metrics.lineHeight <= 0)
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

		std::vector<TextGlyph> glyphs;
		std::size_t cursor = 0;
		while (cursor < command.text.size())
		{
			char code = 0;
			if (bitmapDeclaration && ConsumeColorControl(command.text, cursor, bitmapDeclaration->colorOverrides, code))
			{
				colour = bitmapDeclaration->colorOverrides.at(code);
				continue;
			}
			const char32_t codepoint = DecodeGuiUtf8(command.text, cursor);
			if (codepoint == U'\r' || codepoint == U'\n')
			{
				if (codepoint == U'\r' && cursor < command.text.size() && command.text[cursor] == '\n') ++cursor;
				glyphs.push_back({nullptr, 0, false, true});
				continue;
			}
			if (codepoint == U'\t')
			{
				const auto* space = source.glyph(face, U' ');
				glyphs.push_back({nullptr, space ? 4 * space->advance : 0, true, false});
				continue;
			}
			const GuiGlyphBox* glyph = source.glyph(face, codepoint);
			if (glyph == nullptr)
			{
				++report.missingGlyphs;
				continue;
			}
			glyphs.push_back({glyph, glyph->advance, codepoint == U' ', false,
				Colour(colour.r, colour.g, colour.b, colour.a)});
		}
		if (command.definition->writingMode == "vertical_rl")
		{
			const int cellHeight = std::max(1, metrics.lineHeight + command.lineSpacing);
			const int cellWidth = metrics.lineHeight;
			const int rows = std::max(1, area.height / cellHeight);
			std::vector<std::vector<std::size_t>> columns(1);
			for (std::size_t index = 0; index < glyphs.size(); ++index)
			{
				if (glyphs[index].newline || (command.wrap && columns.back().size() >= static_cast<std::size_t>(rows)))
				{
					columns.emplace_back();
					if (glyphs[index].newline) continue;
				}
				columns.back().push_back(index);
			}
			int columnX = area.x + area.width - cellWidth;
			const int contentWidth = std::min(area.width, static_cast<int>(columns.size()) * cellWidth);
			if (command.alignment == GuiTextAlignment::Center)
				columnX = area.x + (area.width + contentWidth) / 2 - cellWidth;
			else if (command.alignment == GuiTextAlignment::Left)
				columnX = area.x + contentWidth - cellWidth;
			const auto clip = command.hasClipRect ? Intersect(command.clipRect, area) : area;
			for (const auto& column : columns)
			{
				int rowY = area.y;
				for (const auto index : column)
				{
					const auto& placed = glyphs[index];
					if (const auto* glyph = placed.box; glyph && glyph->width && glyph->height)
					{
						GuiDrawQuad quad;
						quad.destination = {columnX + (cellWidth - placed.advance) / 2 + glyph->bearingX,
							rowY + metrics.ascender - glyph->bearingY, glyph->width, glyph->height};
						quad.source = {glyph->atlasX, glyph->atlasY, glyph->width, glyph->height};
						quad.texture = face;
						quad.colour = placed.colour;
						quad.zOrder = command.zOrder;
						quad.hasClip = true;
						quad.clip = clip;
						if (Intersect(quad.destination, clip).width > 0 && Intersect(quad.destination, clip).height > 0)
						{
							output.push_back(std::move(quad));
							++report.quads;
						}
					}
					rowY += cellHeight;
				}
				columnX -= cellWidth;
			}
			if (command.wrap) ++report.wrapped;
			continue;
		}
		const auto lines = BreakLines(glyphs, area.width, command.wrap);
		const bool multiline = command.wrap || lines.size() > 1;
		const std::int32_t lineTop = multiline ? area.y : area.y + (area.height - metrics.lineHeight) / 2;
		const std::int32_t lineAdvance = std::max(1, metrics.lineHeight + command.lineSpacing);
		GuiRect clip = command.clipRect;
		bool hasClip = command.hasClipRect;
		if (multiline)
		{
			clip = hasClip ? Intersect(clip, area) : area;
			hasClip = true;
		}
		for (std::size_t lineIndex = 0; lineIndex < lines.size(); ++lineIndex)
		{
			const auto& line = lines[lineIndex];
			std::int32_t penX = area.x;
			switch (AnchorOf(command.alignment))
			{
			case GuiTextAnchor::Center: penX += (area.width - line.width) / 2; break;
			case GuiTextAnchor::Right: penX += area.width - line.width; break;
			case GuiTextAnchor::Left: break;
			}
			const auto baseline = lineTop + static_cast<std::int32_t>(lineIndex) * lineAdvance + metrics.ascender;
			if (hasClip && baseline - metrics.ascender >= clip.y + clip.height) break;
			for (std::size_t glyphIndex = line.begin; glyphIndex < line.end; ++glyphIndex)
			{
				const auto& placed = glyphs[glyphIndex];
				const auto* glyph = placed.box;
				if (glyph == nullptr || glyph->width == 0 || glyph->height == 0)
				{
					penX += placed.advance;
					continue;
				}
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
				quad.texture = face;
				quad.colour = placed.colour;
				quad.zOrder = command.zOrder;
				quad.hasClip = hasClip;
				quad.clip = clip;
				if (!hasClip || (Intersect(quad.destination, clip).width > 0 && Intersect(quad.destination, clip).height > 0))
				{
					output.push_back(std::move(quad));
					++report.quads;
				}
				penX += placed.advance;
			}
		}
	}
	return output;
}

}
