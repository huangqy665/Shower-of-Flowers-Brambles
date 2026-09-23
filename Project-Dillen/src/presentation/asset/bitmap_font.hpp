#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dillen::presentation {

// The AngelCode BMFont text descriptor, parsed and nothing more.
//
// A bitmap font is a pre-baked atlas: the glyphs were rasterised once, at one
// size, into an image, and this file says where each one is. That is exactly
// what TextAtlas's TTF path was built to avoid -- baking fixes the interface
// to a single size. It is supported anyway because a corpus that already
// shipped its UI this way has no scalable original to go back to: the bitmap
// IS the source. Both paths land in the same TextAtlas, so nothing downstream
// learns which one a font came from.
//
// Parsing is kept separate from the image so it can be tested on text alone.
// The descriptor is a plain list of `key=value` on tagged lines, which is
// forgiving to read and easy to get subtly wrong, so every field this needs is
// required explicitly rather than defaulted.
//
// Two properties of the real corpus files drove the details here: they use
// CRLF, and they carry no `chnl` field (that is a later BMFont revision), so
// the page's coverage channel cannot be read from the descriptor and is the
// image reader's decision.

struct BitmapFontGlyph
{
    char32_t codepoint = 0;
    // Box within the page image, top-origin.
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    // BMFont's own sense: xoffset from the pen, yoffset DOWN from the top of
    // the line box. Converting yoffset to a baseline-relative bearing needs
    // `base`, which is why that is carried below rather than folded in here.
    std::int16_t xOffset = 0;
    std::int16_t yOffset = 0;
    std::int16_t xAdvance = 0;
};

struct BitmapFont
{
    // From the `common` line.
    std::uint16_t pageWidth = 0;
    std::uint16_t pageHeight = 0;
    std::int32_t lineHeight = 0;
    // Top of the line box to the baseline.
    std::int32_t base = 0;
    // From `info size=`, absolute: BMFont writes it negative to mean "this was
    // matched to character height rather than em size", which is a statement
    // about how the bake was configured and not a negative size.
    std::int32_t pixelSize = 0;
    // Sorted by codepoint, unique. Surrogate halves the descriptor may list
    // are absent: no well-formed UTF-8 decodes to one, so such a box could
    // never be addressed. See the parser for why they are skipped rather
    // than refused.
    std::vector<BitmapFontGlyph> glyphs;
};

enum class BitmapFontStatus
{
    Ok,
    // A required line or field is absent or unreadable.
    Malformed,
    // More than one page. A multi-page font needs more than one image, and an
    // asset declares one -- refused rather than silently reading page 0.
    MultiPageUnsupported,
    // Two `char` lines claim the same codepoint, or a codepoint is not one.
    GlyphInvalid,
    NoGlyphs
};

struct BitmapFontResult
{
    BitmapFontStatus status = BitmapFontStatus::Ok;
    std::string message;
    BitmapFont font;

    explicit operator bool() const noexcept
    {
        return status == BitmapFontStatus::Ok;
    }
};

// `text` is the whole descriptor. Boxes are NOT checked against a page here --
// the page's real dimensions come from the decoded image, and checking against
// the descriptor's own claim would only prove it agrees with itself.
BitmapFontResult ParseBitmapFont(const std::string& text);

}
