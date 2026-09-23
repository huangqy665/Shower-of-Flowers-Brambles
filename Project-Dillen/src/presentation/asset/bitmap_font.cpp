#include "bitmap_font.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <string_view>

namespace dillen::presentation {

namespace {

BitmapFontResult Fail(
    BitmapFontStatus status,
    std::string message
)
{
    BitmapFontResult result;
    result.status = status;
    result.message = std::move(message);
    return result;
}

// One line, with the trailing CR the real files carry removed.
//
// The corpus descriptors are CRLF. Leaving the CR on would make the last
// field of every line fail to parse as a number, which is the kind of fault
// that looks like a corrupt file rather than a line-ending.
std::string_view NextLine(std::string_view text, std::size_t& cursor)
{
    const std::size_t begin = cursor;
    while (cursor < text.size() && text[cursor] != '\n')
    {
        ++cursor;
    }
    std::size_t end = cursor;
    if (cursor < text.size())
    {
        ++cursor;
    }
    if (end > begin && text[end - 1] == '\r')
    {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::string_view Tag(std::string_view line)
{
    const std::size_t begin = line.find_first_not_of(" \t");
    if (begin == std::string_view::npos)
    {
        return {};
    }
    const std::size_t end = line.find_first_of(" \t", begin);
    return line.substr(
        begin,
        end == std::string_view::npos ? std::string_view::npos : end - begin
    );
}

// Reads `key=` from a line and returns the raw value token.
//
// Values are either bare or double quoted; a quoted value may contain spaces
// (`face="Arial Black"`), so the quote has to be honoured even though nothing
// here reads a quoted field as a number. The match is on a whole key, so
// `base=` never matches inside `xbase=` and `id=` never matches inside
// `char id=` -- getting that wrong would silently read the wrong field.
bool FindValue(
    std::string_view line,
    std::string_view key,
    std::string_view& output
)
{
    std::size_t cursor = 0;
    while (cursor < line.size())
    {
        const std::size_t equals = line.find('=', cursor);
        if (equals == std::string_view::npos)
        {
            return false;
        }
        std::size_t keyBegin = equals;
        while (keyBegin > 0
            && line[keyBegin - 1] != ' '
            && line[keyBegin - 1] != '\t')
        {
            --keyBegin;
        }
        const std::string_view found =
            line.substr(keyBegin, equals - keyBegin);
        std::size_t valueBegin = equals + 1;
        std::size_t valueEnd = valueBegin;
        if (valueBegin < line.size() && line[valueBegin] == '"')
        {
            ++valueBegin;
            valueEnd = line.find('"', valueBegin);
            if (valueEnd == std::string_view::npos)
            {
                return false;
            }
            cursor = valueEnd + 1;
        }
        else
        {
            valueEnd = line.find_first_of(" \t", valueBegin);
            if (valueEnd == std::string_view::npos)
            {
                valueEnd = line.size();
            }
            cursor = valueEnd;
        }
        if (found == key)
        {
            output = line.substr(valueBegin, valueEnd - valueBegin);
            return true;
        }
    }
    return false;
}

bool ReadInt(
    std::string_view line,
    std::string_view key,
    std::int64_t& output
)
{
    std::string_view value;
    if (!FindValue(line, key, value) || value.empty())
    {
        return false;
    }
    const char* begin = value.data();
    const char* end = value.data() + value.size();
    if (!value.empty() && value.front() == '+')
    {
        ++begin;
    }
    const auto result = std::from_chars(begin, end, output);
    return result.ec == std::errc{} && result.ptr == end;
}

bool InRange(std::int64_t value, std::int64_t low, std::int64_t high)
{
    return value >= low && value <= high;
}

}

BitmapFontResult ParseBitmapFont(const std::string& text)
{
    BitmapFontResult result;
    BitmapFont& font = result.font;

    bool sawInfo = false;
    bool sawCommon = false;
    std::size_t cursor = 0;
    const std::string_view view(text);

    while (cursor < view.size())
    {
        const std::string_view line = NextLine(view, cursor);
        const std::string_view tag = Tag(line);
        if (tag.empty())
        {
            continue;
        }

        if (tag == "info")
        {
            std::int64_t size = 0;
            if (!ReadInt(line, "size", size))
            {
                return Fail(
                    BitmapFontStatus::Malformed,
                    "the info line declares no readable size"
                );
            }
            const std::int64_t absolute = size < 0 ? -size : size;
            if (!InRange(absolute, 1, 4096))
            {
                return Fail(
                    BitmapFontStatus::Malformed,
                    "the declared font size is not usable"
                );
            }
            font.pixelSize = static_cast<std::int32_t>(absolute);
            sawInfo = true;
            continue;
        }

        if (tag == "common")
        {
            std::int64_t lineHeight = 0;
            std::int64_t base = 0;
            std::int64_t scaleW = 0;
            std::int64_t scaleH = 0;
            std::int64_t pages = 0;
            if (!ReadInt(line, "lineHeight", lineHeight)
                || !ReadInt(line, "base", base)
                || !ReadInt(line, "scaleW", scaleW)
                || !ReadInt(line, "scaleH", scaleH)
                || !ReadInt(line, "pages", pages))
            {
                return Fail(
                    BitmapFontStatus::Malformed,
                    "the common line is missing a required field"
                );
            }
            if (pages != 1)
            {
                return Fail(
                    BitmapFontStatus::MultiPageUnsupported,
                    "only a single-page bitmap font is supported, this one "
                    "declares " + std::to_string(pages)
                );
            }
            if (!InRange(scaleW, 1, 65535)
                || !InRange(scaleH, 1, 65535)
                || !InRange(lineHeight, 1, 65535)
                || !InRange(base, 0, 65535))
            {
                return Fail(
                    BitmapFontStatus::Malformed,
                    "the common line's dimensions are not usable"
                );
            }
            font.pageWidth = static_cast<std::uint16_t>(scaleW);
            font.pageHeight = static_cast<std::uint16_t>(scaleH);
            font.lineHeight = static_cast<std::int32_t>(lineHeight);
            font.base = static_cast<std::int32_t>(base);
            sawCommon = true;
            continue;
        }

        if (tag == "char")
        {
            std::int64_t id = 0;
            std::int64_t x = 0;
            std::int64_t y = 0;
            std::int64_t width = 0;
            std::int64_t height = 0;
            std::int64_t xOffset = 0;
            std::int64_t yOffset = 0;
            std::int64_t xAdvance = 0;
            if (!ReadInt(line, "id", id)
                || !ReadInt(line, "x", x)
                || !ReadInt(line, "y", y)
                || !ReadInt(line, "width", width)
                || !ReadInt(line, "height", height)
                || !ReadInt(line, "xoffset", xOffset)
                || !ReadInt(line, "yoffset", yOffset)
                || !ReadInt(line, "xadvance", xAdvance))
            {
                return Fail(
                    BitmapFontStatus::Malformed,
                    "a char line is missing a required field"
                );
            }
            if (!InRange(id, 0, 0x10FFFF))
            {
                return Fail(
                    BitmapFontStatus::GlyphInvalid,
                    "char id " + std::to_string(id) + " is not a codepoint"
                );
            }
            // Surrogate halves are skipped, not refused.
            //
            // The corpus CJK descriptor carries about a thousand of them: its
            // baker walked the 16-bit code unit space and treated D800..DFFF
            // as characters. They are not -- no well-formed UTF-8 decodes to
            // one -- so these boxes can never be addressed by any string the
            // text layer will ever be handed. Dropping them loses nothing
            // reachable, while refusing the file over them would make the only
            // Chinese font in the corpus unloadable. Noncharacters like
            // U+FDD0..FDEF are kept: unlike surrogates they do decode, so
            // discarding them would be a judgement about content rather than
            // about what can be represented.
            if (InRange(id, 0xD800, 0xDFFF))
            {
                continue;
            }
            if (!InRange(x, 0, 65535)
                || !InRange(y, 0, 65535)
                || !InRange(width, 0, 65535)
                || !InRange(height, 0, 65535)
                || !InRange(xOffset, -32768, 32767)
                || !InRange(yOffset, -32768, 32767)
                || !InRange(xAdvance, -32768, 32767))
            {
                return Fail(
                    BitmapFontStatus::GlyphInvalid,
                    "char id " + std::to_string(id)
                        + " has a box or metric out of range"
                );
            }
            BitmapFontGlyph glyph;
            glyph.codepoint = static_cast<char32_t>(id);
            glyph.x = static_cast<std::uint16_t>(x);
            glyph.y = static_cast<std::uint16_t>(y);
            glyph.width = static_cast<std::uint16_t>(width);
            glyph.height = static_cast<std::uint16_t>(height);
            glyph.xOffset = static_cast<std::int16_t>(xOffset);
            glyph.yOffset = static_cast<std::int16_t>(yOffset);
            glyph.xAdvance = static_cast<std::int16_t>(xAdvance);
            font.glyphs.push_back(glyph);
            continue;
        }

        // `page`, `chars`, `kernings` and `kerning` are read past.
        //
        // Kerning in particular: the corpus files carry pairs, and this drops
        // them, because GlyphMetrics has nowhere to put a pair and Measure and
        // LayoutText do not apply one. Dropping it costs a little spacing
        // fidelity on the Latin faces that have it; pretending to carry it
        // while nothing applied it would cost more.
    }

    if (!sawInfo || !sawCommon)
    {
        return Fail(
            BitmapFontStatus::Malformed,
            "the descriptor has no info or common line"
        );
    }
    if (font.glyphs.empty())
    {
        return Fail(
            BitmapFontStatus::NoGlyphs,
            "the descriptor declares no glyphs"
        );
    }

    std::sort(
        font.glyphs.begin(),
        font.glyphs.end(),
        [](const BitmapFontGlyph& first, const BitmapFontGlyph& second)
        {
            return first.codepoint < second.codepoint;
        }
    );
    for (std::size_t at = 1; at < font.glyphs.size(); ++at)
    {
        if (font.glyphs[at].codepoint == font.glyphs[at - 1].codepoint)
        {
            return Fail(
                BitmapFontStatus::GlyphInvalid,
                "codepoint "
                    + std::to_string(
                        static_cast<std::uint32_t>(font.glyphs[at].codepoint))
                    + " is declared twice"
            );
        }
    }
    return result;
}

}
