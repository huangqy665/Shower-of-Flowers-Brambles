#include "text_atlas.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <utility>
#include <fstream>
#include <iterator>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "asset/bitmap_font.hpp"
#include "asset/dds_image.hpp"
#include "asset/tga_image.hpp"
#include "package_content_digest.hpp"

namespace dillen::presentation {

namespace {

// Padding between glyph boxes in the atlas. One pixel, so a backend sampling
// with any filter cannot pull coverage from the neighbouring glyph.
constexpr std::int32_t kGlyphPadding = 1;
constexpr std::uint8_t kBitmapInkThreshold = 255 * 2 / 5;

// The atlas is at most 4096 x 4096.
//
// That is one sheet, and it is enough for the case that made the old
// single-row packer unusable: the common CJK block is about twenty thousand
// glyphs, which at a UI size is roughly 5.4 million covered pixels against the
// 16.7 million a 4096 square holds. In one row those glyphs would have been a
// quarter of a million pixels wide and no texture at all.
//
// A declaration that does NOT fit is refused rather than truncated. Silently
// dropping the tail of a range is how a font ends up missing exactly the
// characters nobody tested with.
constexpr std::int32_t kMaxAtlasWidth = 4096;
constexpr std::int32_t kMaxAtlasHeight = 4096;

// A shelf packer.
//
// Glyphs go left to right on a shelf whose height is the tallest glyph placed
// on it; when the next one does not fit, a new shelf starts below. Sorting
// first would pack tighter, but it would also make the atlas layout depend on
// a sort of floating-point-derived heights, and the layout is something probes
// assert about. Insertion order is what the Package declared.
struct Shelf
{
    std::int32_t x = kGlyphPadding;
    std::int32_t y = kGlyphPadding;
    std::int32_t height = 0;
};

// `32-126,0x4E00-0x9FFF`. Decimal or hex, inclusive on both ends.
bool ParseCodepointRanges(
    const std::string& text,
    std::vector<std::pair<char32_t, char32_t>>& output
)
{
    const auto number = [](const std::string& piece, char32_t& value)
    {
        if (piece.empty())
        {
            return false;
        }
        const bool hex = piece.size() > 2 && piece[0] == '0'
            && (piece[1] == 'x' || piece[1] == 'X');
        std::uint64_t parsed = 0;
        for (std::size_t index = hex ? 2u : 0u; index < piece.size(); ++index)
        {
            const char character = piece[index];
            std::uint64_t digit = 0;
            if (character >= '0' && character <= '9')
            {
                digit = static_cast<std::uint64_t>(character - '0');
            }
            else if (hex && character >= 'a' && character <= 'f')
            {
                digit = static_cast<std::uint64_t>(character - 'a') + 10u;
            }
            else if (hex && character >= 'A' && character <= 'F')
            {
                digit = static_cast<std::uint64_t>(character - 'A') + 10u;
            }
            else
            {
                return false;
            }
            parsed = parsed * (hex ? 16u : 10u) + digit;
            if (parsed > 0x10FFFF)
            {
                return false;
            }
        }
        value = static_cast<char32_t>(parsed);
        return true;
    };

    std::size_t cursor = 0;
    while (cursor <= text.size())
    {
        const std::size_t comma = text.find(',', cursor);
        const std::string piece = text.substr(
            cursor,
            comma == std::string::npos ? std::string::npos : comma - cursor
        );
        const std::size_t dash = piece.find('-');
        if (dash == std::string::npos)
        {
            return false;
        }
        char32_t low = 0;
        char32_t high = 0;
        if (!number(piece.substr(0, dash), low)
            || !number(piece.substr(dash + 1), high)
            || high < low)
        {
            return false;
        }
        output.push_back({low, high});
        if (comma == std::string::npos)
        {
            break;
        }
        cursor = comma + 1;
    }
    return !output.empty();
}

bool ReadUnsigned(
    const presentation_contract::PresentationAsset& asset,
    const std::string& key,
    std::int32_t& output,
    std::string& message
)
{
    const auto entry = asset.properties.find(key);
    if (entry == asset.properties.end() || entry->second.empty())
    {
        message = "property '" + key + "' is missing";
        return false;
    }
    std::int64_t value = 0;
    for (const char character : entry->second)
    {
        if (character < '0' || character > '9')
        {
            message = "property '" + key + "' is not a number";
            return false;
        }
        value = value * 10 + (character - '0');
        if (value > 0x7FFFFFFF)
        {
            message = "property '" + key + "' is out of range";
            return false;
        }
    }
    output = static_cast<std::int32_t>(value);
    return true;
}

bool ApplyGlyphOrigins(
    const presentation_contract::PresentationAsset& asset,
    BitmapFont& font,
    std::string& message
)
{
    constexpr std::string_view prefix = "glyph_origin_";
    const auto number = [](std::string_view text, auto& value) {
        if (text.empty()) return false;
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, value);
        return parsed.ec == std::errc{} && parsed.ptr == end;
    };
    for (const auto& [key, value] : asset.properties)
    {
        if (std::string_view(key).substr(0, prefix.size()) != prefix) continue;
        const auto identifier = std::string_view(key).substr(prefix.size());
        const std::string_view origin(value);
        const auto comma = origin.find(',');
        std::uint32_t glyphId = 0;
        std::uint16_t left = 0;
        std::uint16_t top = 0;
        if (!number(identifier, glyphId) || (identifier.size() > 1 && identifier.front() == '0')
            || comma == std::string_view::npos || !number(origin.substr(0, comma), left)
            || !number(origin.substr(comma + 1), top))
        {
            message = "invalid bitmap glyph origin: " + key + " = " + value;
            return false;
        }
        const auto glyph = std::lower_bound(font.glyphs.begin(), font.glyphs.end(), glyphId,
            [](const BitmapFontGlyph& entry, std::uint32_t id) { return entry.codepoint < id; });
        if (glyph == font.glyphs.end() || glyph->codepoint != glyphId
            || left + glyph->width > font.pageWidth || top + glyph->height > font.pageHeight)
        {
            message = "unknown glyph or out-of-page bitmap origin: " + key;
            return false;
        }
        glyph->x = left;
        glyph->y = top;
    }
    return true;
}

}

TextAtlas::~TextAtlas()
{
    Release();
}

void TextAtlas::Release()
{
    loaded_ = false;
    characterSet_.clear();
    unicodeGlyphIds_ = true;
    bitmap_.clear();
    glyphs_.clear();
    width_ = 0;
    height_ = 0;
    pixelSize_ = 0;
    lineHeight_ = 0;
    ascender_ = 0;
    ranges_.clear();
}

TextAtlasStatus TextAtlas::Load(
    const presentation_contract::PresentationAsset& asset,
    std::string& message,
    std::vector<std::uint8_t>* bitmapRgba
)
{
    Release();
    if (bitmapRgba) bitmapRgba->clear();
    if (asset.kind != "font")
    {
        message = "asset '" + asset.canonicalName + "' is a " + asset.kind;
        return TextAtlasStatus::AssetInvalid;
    }
    const auto format = asset.properties.find("format");
    if (format == asset.properties.end())
    {
        message = "the font declares no format";
        return TextAtlasStatus::AssetInvalid;
    }
    // Two sources, one atlas.
    //
    // `truetype` rasterises an outline at the size the asset asks for.
    // `bitmap` adopts an atlas somebody already baked, because a corpus that
    // shipped its UI that way has no outline to go back to. Everything past
    // this point -- Glyph, Measure, LayoutText, the bitmap a backend uploads
    // -- is the same either way, which is the only reason having two is
    // tolerable.
    if (format->second == "bitmap")
    {
        return LoadBitmap(asset, message, bitmapRgba);
    }
    if (format->second != "truetype")
    {
        message = "the font declares an unknown format: " + format->second;
        return TextAtlasStatus::AssetInvalid;
    }
    std::int32_t pixelSize = 0;
    std::int32_t first = 0;
    std::int32_t last = 0;
    if (!ReadUnsigned(asset, "pixel_size", pixelSize, message)
        || !ReadUnsigned(asset, "first_codepoint", first, message)
        || !ReadUnsigned(asset, "last_codepoint", last, message))
    {
        return TextAtlasStatus::AssetInvalid;
    }
    if (pixelSize <= 0 || pixelSize > 256 || first < 0 || last < first
        || last > 0x10FFFF)
    {
        message = "the declared pixel size or codepoint range is not usable";
        return TextAtlasStatus::AssetInvalid;
    }

    // The ranges to rasterise.
    //
    // `codepoints` is the general form -- a comma separated list of `A-B`,
    // decimal or 0x hex -- because the interesting ranges are not contiguous:
    // a Chinese UI wants Latin punctuation and a block starting at U+4E00 and
    // nothing in the twenty thousand codepoints between. `first_codepoint` and
    // `last_codepoint` remain as the one-range shorthand.
    std::vector<std::pair<char32_t, char32_t>> ranges;
    const auto listed = asset.properties.find("codepoints");
    if (listed != asset.properties.end() && !listed->second.empty())
    {
        if (!ParseCodepointRanges(listed->second, ranges))
        {
            message = "codepoints is not a list of ranges";
            return TextAtlasStatus::AssetInvalid;
        }
    }
    else
    {
        ranges.push_back({
            static_cast<char32_t>(first),
            static_cast<char32_t>(last)
        });
    }
    std::size_t declared = 0;
    for (const auto& range : ranges)
    {
        declared += static_cast<std::size_t>(range.second - range.first) + 1;
    }
    if (declared == 0 || declared > 100000)
    {
        message = "the declared codepoint ranges are empty or absurdly large";
        return TextAtlasStatus::AssetInvalid;
    }

    const std::filesystem::path payload =
        std::filesystem::path(asset.source.physicalDirectory)
            / asset.assetPath;
    std::string bytes;
    {
        std::ifstream stream(payload, std::ios::binary);
        if (!stream)
        {
            message = "payload " + payload.string() + " could not be opened";
            return TextAtlasStatus::PayloadMissing;
        }
        bytes.assign(
            std::istreambuf_iterator<char>(stream),
            std::istreambuf_iterator<char>()
        );
    }
    if (bytes.empty())
    {
        message = "the font payload is empty";
        return TextAtlasStatus::PayloadMissing;
    }

    // Before FreeType sees a byte. A font file is parsed by a large C library
    // with a long history of being fed hostile input; the digest is what says
    // these are the bytes the Package shipped, and checking it afterwards
    // would be checking it after the risk was taken.
    const std::string digest = kernel::ComputeContentDigest(bytes);
    if (digest != asset.assetDigest)
    {
        message = "payload digest " + digest + " does not match the declared "
            + asset.assetDigest;
        return TextAtlasStatus::DigestMismatch;
    }

    FT_Library library = nullptr;
    if (FT_Init_FreeType(&library) != 0)
    {
        message = "the font library did not initialise";
        return TextAtlasStatus::FontRejected;
    }
    FT_Face face = nullptr;
    if (FT_New_Memory_Face(
            library,
            reinterpret_cast<const FT_Byte*>(bytes.data()),
            static_cast<FT_Long>(bytes.size()),
            0,
            &face) != 0)
    {
        FT_Done_FreeType(library);
        message = "the font payload is not a face this library can read";
        return TextAtlasStatus::FontRejected;
    }
    if (FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(pixelSize)) != 0)
    {
        FT_Done_Face(face);
        FT_Done_FreeType(library);
        message = "the face does not accept the declared pixel size";
        return TextAtlasStatus::FontRejected;
    }

    const std::size_t count = declared;
    glyphs_.assign(count, GlyphMetrics{});
    ranges_.clear();
    {
        std::uint32_t base = 0;
        for (const auto& range : ranges)
        {
            ranges_.push_back({
                range.first,
                range.second,
                base
            });
            base += static_cast<std::uint32_t>(
                range.second - range.first) + 1u;
        }
    }

    // Two passes. The first measures every glyph so the atlas can be sized
    // exactly; the second blits. Growing a bitmap while blitting into it would
    // make the layout depend on the order glyphs happened to be rasterised in.
    struct Raster
    {
        std::vector<std::uint8_t> coverage;
        std::int32_t width = 0;
        std::int32_t height = 0;
    };
    std::vector<Raster> rasters(count);

    // Shelves, not one row. See kMaxAtlasWidth.
    //
    // The sheet width is declarable so a Package can target a device with a
    // smaller texture limit -- and so the wrapping itself is reachable by a
    // test: the Latin ranges this project ships fit in one shelf at 4096, so
    // a gate that could only use the default would pass whether the packer
    // wrapped or not.
    std::int32_t sheetWidth = kMaxAtlasWidth;
    {
        const auto declaredWidth =
            asset.properties.find("atlas_max_width");
        if (declaredWidth != asset.properties.end()
            && !declaredWidth->second.empty())
        {
            std::int32_t value = 0;
            std::string reason;
            if (!ReadUnsigned(asset, "atlas_max_width", value, reason)
                || value < 64 || value > kMaxAtlasWidth)
            {
                FT_Done_Face(face);
                FT_Done_FreeType(library);
                message = "atlas_max_width is not between 64 and 4096";
                return TextAtlasStatus::AssetInvalid;
            }
            sheetWidth = value;
        }
    }
    Shelf shelf;
    std::int32_t atlasWidth = kGlyphPadding;
    std::int32_t atlasHeight = 0;
    std::size_t index = 0;
    for (const CodepointRange& range : ranges_)
    for (char32_t codepoint = range.first;
        codepoint <= range.last;
        ++codepoint, ++index)
    {
        // A codepoint the face does not map returns glyph 0 -- .notdef, the
        // hollow box -- and FT_Load_Char reports success for it. Accepting
        // that would mean a Package could declare any range at all and get
        // boxes, which is the substitution this layer refuses everywhere
        // else. A declaration has to be one the font can actually keep.
        if (FT_Get_Char_Index(face, static_cast<FT_ULong>(codepoint)) == 0
            || FT_Load_Char(
                face,
                static_cast<FT_ULong>(codepoint),
                FT_LOAD_RENDER | FT_LOAD_TARGET_MONO) != 0)
        {
            FT_Done_Face(face);
            FT_Done_FreeType(library);
            message = "the face has no glyph for codepoint "
                + std::to_string(static_cast<std::uint32_t>(codepoint));
            return TextAtlasStatus::FontRejected;
        }
        const FT_GlyphSlot slot = face->glyph;
        const auto& bitmap = slot->bitmap;
        int bitsPerPixel = 0;
        switch (bitmap.pixel_mode)
        {
        case FT_PIXEL_MODE_MONO: bitsPerPixel = 1; break;
        case FT_PIXEL_MODE_GRAY2: bitsPerPixel = 2; break;
        case FT_PIXEL_MODE_GRAY4: bitsPerPixel = 4; break;
        case FT_PIXEL_MODE_GRAY: bitsPerPixel = 8; break;
        default:
            FT_Done_Face(face);
            FT_Done_FreeType(library);
            message = "unsupported glyph bitmap format";
            return TextAtlasStatus::FontRejected;
        }
        Raster& raster = rasters[index];
        raster.width = static_cast<std::int32_t>(bitmap.width);
        raster.height = static_cast<std::int32_t>(bitmap.rows);
        raster.coverage.resize(
            static_cast<std::size_t>(raster.width) * raster.height
        );
        bool hasInk = false;
        for (std::int32_t row = 0; row < raster.height && raster.width; ++row)
        {
            const auto sourceRow = bitmap.pitch < 0 ? raster.height - 1 - row : row;
            const auto* source = bitmap.buffer + static_cast<std::ptrdiff_t>(sourceRow) * std::abs(bitmap.pitch);
            auto* target = raster.coverage.data() + static_cast<std::size_t>(row) * raster.width;
            for (std::int32_t column = 0; column < raster.width; ++column)
            {
                const auto bit = column * bitsPerPixel;
                target[column] = (source[bit / 8] & (0x80u >> (bit % 8))) ? 255 : 0;
                hasInk |= target[column] != 0;
            }
        }
        if (!hasInk) raster.width = raster.height = 0;

        GlyphMetrics& metrics = glyphs_[index];
        metrics.width = static_cast<std::uint16_t>(raster.width);
        metrics.height = static_cast<std::uint16_t>(raster.height);
        metrics.bearingX = static_cast<std::int16_t>(slot->bitmap_left);
        metrics.bearingY = static_cast<std::int16_t>(slot->bitmap_top);
        // 26.6 fixed point, rounded to whole pixels once and stored. Carrying
        // the fraction would put a rounding rule between the measurement a
        // probe asserts and the pen a backend advances.
        metrics.advance =
            static_cast<std::int16_t>((slot->advance.x + 32) >> 6);
        if (shelf.x + raster.width + kGlyphPadding > sheetWidth
            && shelf.x > kGlyphPadding)
        {
            shelf.y += shelf.height + kGlyphPadding;
            shelf.x = kGlyphPadding;
            shelf.height = 0;
        }
        metrics.atlasX = static_cast<std::uint16_t>(shelf.x);
        metrics.atlasY = static_cast<std::uint16_t>(shelf.y);
        shelf.x += raster.width + kGlyphPadding;
        shelf.height = std::max(shelf.height, raster.height);
        atlasWidth = std::max(atlasWidth, shelf.x);
        atlasHeight = std::max(atlasHeight, shelf.y + shelf.height);
    }
    atlasHeight += kGlyphPadding;
    if (atlasWidth > kMaxAtlasWidth || atlasHeight > kMaxAtlasHeight)
    {
        FT_Done_Face(face);
        FT_Done_FreeType(library);
        message = "the declared codepoints need a "
            + std::to_string(atlasWidth) + "x" + std::to_string(atlasHeight)
            + " atlas, which is larger than 4096x4096";
        return TextAtlasStatus::AssetInvalid;
    }
    // Rounded up to a multiple of four bytes. GL's default unpack alignment is
    // four, and a row that is not a multiple of it is read at a drifting
    // offset -- a font that shears further with every row. The upload sets the
    // alignment to one as well, but this is what makes the hazard impossible
    // rather than merely handled: the smoke test cannot tell a sheared atlas
    // from a correct one by sampling glyph centres, so the guard it cannot
    // check must not be the only thing standing there.
    atlasWidth = (atlasWidth + 3) & ~3;

    pixelSize_ = pixelSize;
    lineHeight_ = static_cast<std::int32_t>(face->size->metrics.height >> 6);
    ascender_ = static_cast<std::int32_t>(face->size->metrics.ascender >> 6);
    FT_Done_Face(face);
    FT_Done_FreeType(library);

    width_ = static_cast<std::uint16_t>(atlasWidth);
    height_ = static_cast<std::uint16_t>(atlasHeight);
    bitmap_.assign(
        static_cast<std::size_t>(width_) * height_,
        0
    );
    for (std::size_t glyphIndex = 0; glyphIndex < count; ++glyphIndex)
    {
        const Raster& raster = rasters[glyphIndex];
        const GlyphMetrics& metrics = glyphs_[glyphIndex];
        for (std::int32_t row = 0; row < raster.height; ++row)
        {
            const std::size_t target =
                static_cast<std::size_t>(metrics.atlasY + row) * width_
                    + metrics.atlasX;
            std::copy(
                raster.coverage.begin()
                    + static_cast<std::ptrdiff_t>(row) * raster.width,
                raster.coverage.begin()
                    + static_cast<std::ptrdiff_t>(row + 1) * raster.width,
                bitmap_.begin() + static_cast<std::ptrdiff_t>(target)
            );
        }
    }

    loaded_ = true;
    return TextAtlasStatus::Ok;
}

TextAtlasStatus TextAtlas::LoadBitmap(
    const presentation_contract::PresentationAsset& asset,
    std::string& message,
    std::vector<std::uint8_t>* bitmapRgba
)
{
    // The codepoint set of a baked atlas is whatever was baked. An asset that
    // also declares a range is stating something the file already decides, so
    // it is refused rather than ignored -- an author who wrote it believes it
    // is doing something.
    for (const char* property : {
             "codepoints", "first_codepoint", "last_codepoint", "pixel_size"})
    {
        if (asset.properties.find(property) != asset.properties.end())
        {
            message = std::string("a bitmap font takes its ") + property
                + " from the descriptor, so declaring one is a contradiction";
            return TextAtlasStatus::AssetInvalid;
        }
    }
    const auto pageProperty = asset.properties.find("page_asset");
    const auto pageDigestProperty = asset.properties.find("page_digest");
    if (pageProperty == asset.properties.end()
        || pageProperty->second.empty()
        || pageDigestProperty == asset.properties.end()
        || pageDigestProperty->second.empty())
    {
        message = "a bitmap font declares page_asset and page_digest";
        return TextAtlasStatus::AssetInvalid;
    }
    // The page is a SECOND payload path out of the same declaration, and it
    // gets the same containment rule as the first.
    //
    // `asset` is checked by the parser, which cannot check this one: properties
    // are an open string map and the parser has no business knowing that one
    // key happens to name a file. So it is checked here, where the path is
    // about to be resolved. Without it a skin could write
    // `page_asset = ../../../secrets.dds` and this would read it -- exactly
    // what the guard on `asset` exists to prevent, reachable through the door
    // next to it.
    {
        const std::string& page = pageProperty->second;
        bool valid = page.front() != '/'
            && page.front() != '\\'
            && page.find(':') == std::string::npos;
        for (std::size_t begin = 0; valid && begin <= page.size();)
        {
            std::size_t end = begin;
            while (end < page.size() && page[end] != '/' && page[end] != '\\')
            {
                ++end;
            }
            const std::string segment = page.substr(begin, end - begin);
            if (segment.empty() || segment == "." || segment == "..")
            {
                valid = false;
                break;
            }
            if (end >= page.size())
            {
                break;
            }
            begin = end + 1;
        }
        if (!valid)
        {
            message = "page_asset must be a relative path inside its own "
                "Package, with no drive, no leading separator and no '.' or "
                "'..' segment";
            return TextAtlasStatus::AssetInvalid;
        }
    }

    const std::filesystem::path directory(asset.source.physicalDirectory);
    const auto read = [&directory](
        const std::string& relative,
        std::string& bytes)
    {
        std::ifstream stream(directory / relative, std::ios::binary);
        if (!stream)
        {
            return false;
        }
        bytes.assign(
            std::istreambuf_iterator<char>(stream),
            std::istreambuf_iterator<char>()
        );
        return true;
    };

    std::string descriptorBytes;
    if (!read(asset.assetPath, descriptorBytes) || descriptorBytes.empty())
    {
        message = "the font descriptor " + asset.assetPath
            + " could not be read";
        return TextAtlasStatus::PayloadMissing;
    }
    std::string pageBytes;
    if (!read(pageProperty->second, pageBytes) || pageBytes.empty())
    {
        message = "the font page " + pageProperty->second
            + " could not be read";
        return TextAtlasStatus::PayloadMissing;
    }

    // Both payloads, before either parser sees a byte. The descriptor is a
    // text file and the page goes through an image decoder; the TTF path
    // checks its one payload first for exactly this reason, and a bitmap font
    // having two is not a reason to check one of them late.
    const std::string descriptorDigest =
        kernel::ComputeContentDigest(descriptorBytes);
    if (descriptorDigest != asset.assetDigest)
    {
        message = "descriptor digest " + descriptorDigest
            + " does not match the declared " + asset.assetDigest;
        return TextAtlasStatus::DigestMismatch;
    }
    const std::string pageDigest = kernel::ComputeContentDigest(pageBytes);
    if (pageDigest != pageDigestProperty->second)
    {
        message = "page digest " + pageDigest
            + " does not match the declared " + pageDigestProperty->second;
        return TextAtlasStatus::DigestMismatch;
    }

    BitmapFontResult parsed = ParseBitmapFont(descriptorBytes);
    if (!parsed)
    {
        message = "the font descriptor was refused: " + parsed.message;
        return TextAtlasStatus::FontRejected;
    }
    std::int32_t inkThreshold = kBitmapInkThreshold;
    std::int32_t firstInkRow = 0;
    if (asset.properties.count("ink_threshold") || asset.properties.count("ink_threshold_first_row"))
    {
        if (!ReadUnsigned(asset, "ink_threshold", inkThreshold, message)
            || (asset.properties.count("ink_threshold_first_row")
                && !ReadUnsigned(asset, "ink_threshold_first_row", firstInkRow, message)))
            return TextAtlasStatus::AssetInvalid;
        if (inkThreshold < 1 || inkThreshold > 255 || firstInkRow >= parsed.font.pageHeight)
        {
            message = "bitmap ink threshold must be 1..255 and start within the page";
            return TextAtlasStatus::AssetInvalid;
        }
    }
    if (!ApplyGlyphOrigins(asset, parsed.font, message)) return TextAtlasStatus::AssetInvalid;
    const BitmapFont& font = parsed.font;
    characterSet_ = font.characterSet;
    unicodeGlyphIds_ = font.unicodeGlyphIds;

    // The page, decoded to RGBA by whichever reader matches the extension.
    // Both normalise to top row first, which is what the descriptor's y
    // coordinates assume -- the TGA files in the corpus are bottom-origin, so
    // taking their bytes unnormalised would mirror every glyph vertically.
    std::vector<std::uint8_t> rgba;
    std::uint32_t pageWidth = 0;
    std::uint32_t pageHeight = 0;
    {
        std::string lowered = pageProperty->second;
        std::transform(
            lowered.begin(),
            lowered.end(),
            lowered.begin(),
            [](unsigned char character)
            {
                return static_cast<char>(std::tolower(character));
            }
        );
        const bool isDds = lowered.size() >= 4
            && lowered.compare(lowered.size() - 4, 4, ".dds") == 0;
        // The decoders take bytes, and the digest above was taken over the
        // same bytes -- one copy, not a re-read that could differ.
        const std::vector<std::uint8_t> pageImage(
            pageBytes.begin(),
            pageBytes.end()
        );
        if (isDds)
        {
            DdsImage image = DecodeDds(pageImage);
            if (image.status != DdsStatus::Ok)
            {
                message = "the font page is not a DDS this reader accepts: "
                    + image.message;
                return TextAtlasStatus::FontRejected;
            }
            rgba = std::move(image.rgba);
            pageWidth = image.width;
            pageHeight = image.height;
        }
        else
        {
            TgaImage image = DecodeTga(pageImage);
            if (image.status != TgaStatus::Ok)
            {
                message = "the font page is not a TGA this reader accepts: "
                    + image.message;
                return TextAtlasStatus::FontRejected;
            }
            rgba = std::move(image.rgba);
            pageWidth = image.width;
            pageHeight = image.height;
        }
    }
    if (pageWidth != font.pageWidth || pageHeight != font.pageHeight)
    {
        message = "the descriptor claims a "
            + std::to_string(font.pageWidth) + "x"
            + std::to_string(font.pageHeight) + " page but the image is "
            + std::to_string(pageWidth) + "x" + std::to_string(pageHeight);
        return TextAtlasStatus::FontRejected;
    }
    if (pageWidth > 0xFFFFu || pageHeight > 0xFFFFu)
    {
        message = "the font page is larger than the atlas can address";
        return TextAtlasStatus::FontRejected;
    }

    // Every box inside the page, checked before anything is copied. A
    // descriptor that points outside its own image is the one input that
    // would otherwise read past the buffer.
    for (const BitmapFontGlyph& glyph : font.glyphs)
    {
        if (static_cast<std::uint32_t>(glyph.x) + glyph.width > pageWidth
            || static_cast<std::uint32_t>(glyph.y) + glyph.height
                > pageHeight)
        {
            message = "the box for codepoint "
                + std::to_string(static_cast<std::uint32_t>(glyph.codepoint))
                + " lies outside the page";
            return TextAtlasStatus::FontRejected;
        }
    }

    // The page is adopted as the atlas rather than repacked: the descriptor's
    // coordinates already address it, and repacking would mean rewriting every
    // box to save nothing.
    width_ = static_cast<std::uint16_t>(pageWidth);
    height_ = static_cast<std::uint16_t>(pageHeight);
    bitmap_.resize(static_cast<std::size_t>(width_) * height_);
    for (std::int32_t row = 0; row < height_; ++row)
    {
        const auto threshold = row < firstInkRow ? kBitmapInkThreshold : inkThreshold;
        const auto start = static_cast<std::size_t>(row) * width_;
        for (std::size_t at = start; at < start + width_; ++at)
        {
            auto& alpha = rgba[at * 4u + 3u];
            alpha = alpha >= threshold ? 255 : 0;
            bitmap_[at] = alpha;
        }
    }

    pixelSize_ = font.pixelSize;
    lineHeight_ = font.lineHeight;
    ascender_ = font.base;

    // Ranges from the runs the descriptor actually has.
    //
    // ranges_ addresses glyphs_ densely as `firstGlyph + (codepoint - first)`,
    // so a run has to be contiguous. A baked CJK page is a few hundred runs
    // rather than one, which costs a longer scan in Glyph and exactly one
    // GlyphMetrics per baked glyph in storage -- no holes, because a run stops
    // wherever the descriptor stops.
    glyphs_.clear();
    glyphs_.reserve(font.glyphs.size());
    ranges_.clear();
    for (std::size_t at = 0; at < font.glyphs.size(); ++at)
    {
        const BitmapFontGlyph& glyph = font.glyphs[at];
        if (at == 0
            || glyph.codepoint != font.glyphs[at - 1].codepoint + 1)
        {
            CodepointRange range;
            range.first = glyph.codepoint;
            range.last = glyph.codepoint;
            range.firstGlyph = static_cast<std::uint32_t>(glyphs_.size());
            ranges_.push_back(range);
        }
        else
        {
            ranges_.back().last = glyph.codepoint;
        }
        GlyphMetrics metrics;
        metrics.atlasX = glyph.x;
        metrics.atlasY = glyph.y;
        metrics.width = glyph.width;
        metrics.height = glyph.height;
        metrics.bearingX = glyph.xOffset;
        // BMFont measures yoffset DOWN from the top of the line box; a bearing
        // is measured UP from the baseline. `base` is the distance between
        // those two origins, so this is the conversion and not an adjustment.
        metrics.bearingY = static_cast<std::int16_t>(font.base - glyph.yOffset);
        metrics.advance = glyph.xAdvance;
        glyphs_.push_back(metrics);
    }

    if (bitmapRgba) *bitmapRgba = std::move(rgba);
    loaded_ = true;
    return TextAtlasStatus::Ok;
}

const GlyphMetrics* TextAtlas::Glyph(char32_t codepoint) const
{
    return unicodeGlyphIds_ || codepoint < 0x80 ? GlyphById(codepoint) : nullptr;
}

const GlyphMetrics* TextAtlas::GlyphById(char32_t codepoint) const
{
    if (!loaded_)
    {
        return nullptr;
    }
    for (const CodepointRange& range : ranges_)
    {
        if (codepoint >= range.first && codepoint <= range.last)
        {
            return &glyphs_[
                range.firstGlyph + (codepoint - range.first)
            ];
        }
    }
    return nullptr;
}

char32_t TextAtlas::DecodeUtf8(const std::string& text, std::size_t& cursor)
{
    constexpr char32_t kReplacement = 0xFFFD;
    if (cursor >= text.size())
    {
        return kReplacement;
    }
    const auto lead = static_cast<unsigned char>(text[cursor]);
    std::size_t extra = 0;
    char32_t value = 0;
    if (lead < 0x80)
    {
        ++cursor;
        return lead;
    }
    if ((lead & 0xE0u) == 0xC0u)
    {
        extra = 1;
        value = lead & 0x1Fu;
    }
    else if ((lead & 0xF0u) == 0xE0u)
    {
        extra = 2;
        value = lead & 0x0Fu;
    }
    else if ((lead & 0xF8u) == 0xF0u)
    {
        extra = 3;
        value = lead & 0x07u;
    }
    else
    {
        // A continuation byte or an illegal lead. Advancing by one is what
        // keeps a malformed string from becoming a loop that never ends.
        ++cursor;
        return kReplacement;
    }
    if (cursor + extra >= text.size())
    {
        ++cursor;
        return kReplacement;
    }
    for (std::size_t step = 1; step <= extra; ++step)
    {
        const auto byte = static_cast<unsigned char>(text[cursor + step]);
        if ((byte & 0xC0u) != 0x80u)
        {
            ++cursor;
            return kReplacement;
        }
        value = (value << 6) | (byte & 0x3Fu);
    }
    cursor += extra + 1;
    return value;
}

std::int32_t TextAtlas::Measure(const std::string& text) const
{
    std::int32_t width = 0;
    std::size_t cursor = 0;
    while (cursor < text.size())
    {
        const char32_t codepoint = DecodeUtf8(text, cursor);
        if (const GlyphMetrics* metrics = Glyph(codepoint))
        {
            width += metrics->advance;
        }
    }
    return width;
}

std::vector<TextQuad> TextAtlas::LayoutText(
    const std::string& text,
    const ControlRect& rect
) const
{
    std::vector<TextQuad> quads;
    if (!loaded_ || rect.width <= 0 || rect.height <= 0)
    {
        return quads;
    }
    quads.reserve(text.size());
    std::int32_t pen = rect.x;
    // The baseline, from centring the line box in the rect. Integer division
    // truncates the same way everywhere, which is the only property this needs.
    const std::int32_t baseline =
        rect.y + (rect.height - lineHeight_) / 2 + ascender_;
    std::size_t cursor = 0;
    while (cursor < text.size())
    {
        const GlyphMetrics* metrics = Glyph(DecodeUtf8(text, cursor));
        if (metrics == nullptr)
        {
            continue;
        }
        if (metrics->width != 0 && metrics->height != 0)
        {
            const std::int32_t left = pen + metrics->bearingX;
            const std::int32_t top = baseline - metrics->bearingY;
            // Whole glyphs only. A glyph clipped down the middle would need
            // the backend to agree about which pixel column the cut falls in,
            // and that agreement is exactly what is not testable here.
            if (left + metrics->width > rect.x + rect.width)
            {
                break;
            }
            quads.push_back({
                left,
                top,
                metrics->width,
                metrics->height,
                metrics->atlasX,
                metrics->atlasY
            });
        }
        pen += metrics->advance;
    }
    return quads;
}

}
