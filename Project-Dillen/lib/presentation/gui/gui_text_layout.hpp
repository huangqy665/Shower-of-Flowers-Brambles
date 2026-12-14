#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "gui_draw_list.hpp"
#include "gui_interpreter.hpp"

namespace dillen::presentation::gui {

// Text, placed -- and turned into the same quads a sprite becomes.
//
// A glyph quad carries a destination, a source rect in texels and a texture
// name, which is exactly what GuiDrawQuad already holds. So text does not get
// a second draw list: the font's page is a texture like any other, named by
// the face, and a whole frame stays one list, one vertex buffer, one set of
// batches sorted by z. A backend that can draw a button can draw a caption.
//
// The one thing that makes that work is a convention the caller has to honour:
// a font page is uploaded EXPANDED TO RGBA, white with coverage in the alpha
// channel. The GUI fragment shader multiplies the sampled texel by the vertex
// colour, so white-with-coverage times the authored colour is precisely
// "tint the glyph, mask by coverage" -- with no second shader and no branch.
// A coverage page uploaded as a single channel would sample as (r, 0, 0, 1)
// and every caption would be red.
//
// Glyphs come from a callback rather than from a font library. The interpreter
// links nothing, and a font atlas lives in dillen::presentation with the
// Kernel and FreeType behind it; asking is what keeps this layer able to run
// in a probe with no world and no GPU. It is the same seam as the five layout
// resolvers and the texture-size callback.

struct GuiGlyphBox
{
	// Where the glyph sits on the font's page, in texels.
	std::uint16_t atlasX = 0;
	std::uint16_t atlasY = 0;
	std::uint16_t width = 0;
	std::uint16_t height = 0;
	// Offset from the pen to the glyph's top-left, and how far the pen moves
	// afterwards. `bearingY` is measured UP from the baseline, which is the
	// convention TextAtlas already converted the BMFont descriptors into.
	std::int16_t bearingX = 0;
	std::int16_t bearingY = 0;
	std::int16_t advance = 0;
};

struct GuiFontFace
{
	// Baseline-to-baseline distance, and the baseline's offset from the top of
	// a line box. Both come from the face, not from the widget.
	std::int32_t lineHeight = 0;
	std::int32_t ascender = 0;
	std::string colorCodesFrom;
};

struct GuiFontSource
{
	// Resolves the FACE a style name maps to, and its vertical metrics.
	// Returning false means the style is not available and the string is
	// skipped -- see the note on missing fonts in the builder.
	std::function<bool(std::string_view style, std::string& face,
		GuiFontFace& metrics)> face;
	std::function<bool(const OutlineFontResource&, std::string&, GuiFontFace&)> outlineFace;
	// One glyph of a face, or null when the face does not bake that codepoint.
	// A missing glyph advances nothing and draws nothing: the corpus fonts
	// bake a selection, not a block, and inventing a box would put a wrong
	// glyph on screen rather than a visible gap.
	std::function<const GuiGlyphBox*(std::string_view face, char32_t)> glyph;
};

// How a string sits inside its control's rect.
enum class GuiTextAnchor
{
	Left,
	Center,
	Right
};

// Sum of advances, for the glyphs this face actually bakes.
std::int32_t MeasureGuiText(
	const std::string& text,
	std::string_view face,
	const GuiFontSource& source,
	const std::unordered_map<char, GuiRgbaColor>& colorOverrides = {}
);

std::string GuiTextGlyphRepertoire(std::string_view text, const GuiInterpreter& interpreter);

GuiTextExtent MeasureHorizontalGuiText(
    const GuiTextCommand& command, const GuiInterpreter& interpreter, const GuiFontSource& source);

// Decodes one UTF-8 sequence at `cursor`, advancing it. Malformed input
// yields U+FFFD and advances one byte, so a bad string costs a wrong glyph
// rather than a loop that never ends.
char32_t DecodeGuiUtf8(const std::string& text, std::size_t& cursor);

// Places the interpreter's text commands as quads.
//
// Native instant and unpictured text boxes start at the top border. Control
// captions retain their single-line centering and multiline inset viewport.
struct GuiTextLayoutReport
{
	std::size_t quads = 0;
	// Commands whose style the source could not resolve.
	std::size_t unresolvedFont = 0;
	// Codepoints the face does not bake, skipped.
	std::size_t missingGlyphs = 0;
	// Commands laid out with automatic wrapping.
	std::size_t wrapped = 0;
};

std::vector<GuiDrawQuad> BuildGuiTextQuads(
	const std::vector<GuiTextCommand>& commands,
	const GuiInterpreter& interpreter,
	const GuiFontSource& source,
	GuiTextLayoutReport& report
);

}
