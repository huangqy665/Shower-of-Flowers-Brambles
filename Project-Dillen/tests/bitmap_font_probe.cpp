// Pre-baked bitmap fonts, against the real corpus files.
//
// The TTF path rasterises an outline at whatever size is asked for. This path
// adopts an atlas somebody already baked, because a corpus that shipped its UI
// that way has no outline to go back to -- the bitmap IS the source. Both land
// in the same TextAtlas, and that is the property worth defending: nothing
// downstream should be able to tell which path a font came from.
//
// Two real fonts are loaded rather than a fixture, because the fixture would be
// written from the same assumptions as the parser. The corpus files disagree
// with the easy assumptions in four ways that a hand-written one would not:
// they are CRLF, they carry no `chnl` field, their TGA pages are bottom-origin,
// and the CJK descriptor holds 24,640 glyphs in several hundred discontiguous
// runs rather than one range.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "asset/bitmap_font.hpp"
#include "package_content_digest.hpp"
#include "presentation_asset.hpp"
#include "text_atlas.hpp"

namespace {

using namespace dillen;

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "bitmap font: " << message << '\n';
        ++failures;
    }
}

std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return {};
    }
    return std::string(
        std::istreambuf_iterator<char>(stream),
        std::istreambuf_iterator<char>()
    );
}

presentation_contract::PresentationAsset MakeAsset(
    const std::filesystem::path& directory,
    const std::string& descriptor,
    const std::string& page
)
{
    presentation_contract::PresentationAsset asset;
    asset.canonicalName = "dillen.test.bitmap_font";
    asset.kind = "font";
    asset.assetPath = descriptor;
    asset.assetDigest =
        kernel::ComputeContentDigest(ReadFile(directory / descriptor));
    asset.properties["format"] = "bitmap";
    asset.properties["page_asset"] = page;
    asset.properties["page_digest"] =
        kernel::ComputeContentDigest(ReadFile(directory / page));
    asset.source.physicalDirectory = directory.string();
    return asset;
}

}

int main()
{
    namespace fs = std::filesystem;

    // The payloads live under the Package's `assets/`, because that is where
    // the file catalog looks for the `.dasset` that declares them and an asset
    // path may not climb out of the directory that declared it. This probe
    // reads them directly, without a Package -- see font_package_probe for the
    // declarations.
    const fs::path fonts =
        fs::path("Dillen-Game") / "presentation" / "fonts" / "assets";
    if (!fs::is_regular_file(fonts / "Arial12.fnt"))
    {
        std::cerr << "bitmap font: cannot find " << fonts.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    // --- the descriptor parser, on its own ------------------------------
    //
    // Parsed directly so a failure here is distinguishable from an image or
    // asset problem, and so the CRLF and run-structure claims are checked
    // against the file rather than inferred from a loaded atlas.
    {
        const presentation::BitmapFontResult latin =
            presentation::ParseBitmapFont(ReadFile(fonts / "Arial12.fnt"));
        if (!latin)
        {
            std::cerr << "bitmap font: Arial12.fnt was refused: "
                      << latin.message << '\n';
            return 2;
        }
        Check(
            latin.font.glyphs.size() == 218u,
            "Arial12.fnt yielded "
                + std::to_string(latin.font.glyphs.size())
                + " glyphs, expected 218"
        );
        Check(
            latin.font.pageWidth == 128 && latin.font.pageHeight == 128,
            "Arial12.fnt page dimensions are wrong"
        );
        Check(
            latin.font.lineHeight == 14 && latin.font.base == 11,
            "Arial12.fnt line metrics are wrong"
        );
        // Sorted and unique is what the range grouping in TextAtlas relies on.
        Check(
            std::is_sorted(
                latin.font.glyphs.begin(),
                latin.font.glyphs.end(),
                [](const presentation::BitmapFontGlyph& a,
                   const presentation::BitmapFontGlyph& b)
                {
                    return a.codepoint < b.codepoint;
                }),
            "the parsed glyphs are not sorted by codepoint"
        );

        const presentation::BitmapFontResult cjk =
            presentation::ParseBitmapFont(ReadFile(fonts / "Arial16chi.fnt"));
        if (!cjk)
        {
            std::cerr << "bitmap font: Arial16chi.fnt was refused: "
                      << cjk.message << '\n';
            return 2;
        }
        Check(
            cjk.font.glyphs.size() == 24640u,
            "Arial16chi.fnt yielded "
                + std::to_string(cjk.font.glyphs.size())
                + " glyphs, expected 24640 encoded glyph identifiers"
        );
        Check(
            std::any_of(
                cjk.font.glyphs.begin(),
                cjk.font.glyphs.end(),
                [](const presentation::BitmapFontGlyph& glyph)
                {
                    return glyph.codepoint >= 0xD800
                        && glyph.codepoint <= 0xDFFF;
                }),
            "encoded GBK glyph identifiers were incorrectly discarded as Unicode surrogates"
        );
        Check(
            cjk.font.characterSet == "GB2312" && !cjk.font.unicodeGlyphIds,
            "the descriptor's encoded glyph address space was lost"
        );
    }

    // --- a Latin TGA font, end to end ------------------------------------
    presentation::TextAtlas latin;
    std::string message;
    const presentation::TextAtlasStatus latinStatus = latin.Load(
        MakeAsset(fonts, "Arial12.fnt", "Arial12.tga"),
        message
    );
    if (latinStatus != presentation::TextAtlasStatus::Ok)
    {
        std::cerr << "bitmap font: Arial12 did not load: " << message << '\n';
        return 3;
    }
    Check(latin.IsLoaded(), "the Latin atlas reports not loaded");
    Check(
        latin.Width() == 128 && latin.Height() == 128,
        "the Latin atlas adopted the wrong page size"
    );
    Check(
        latin.GlyphCount() == 218u,
        "the Latin atlas holds "
            + std::to_string(latin.GlyphCount())
            + " glyphs, expected 218"
    );
    Check(
        latin.LineHeight() == 14 && latin.Ascender() == 11,
        "the Latin atlas took the wrong line metrics"
    );

    // 'A' is at x=18 y=59 w=7 h=8, xoffset=0, yoffset=3, xadvance=7 in the
    // descriptor. The bearing is the conversion this path has to get right:
    // BMFont measures yoffset down from the line top, a bearing is measured up
    // from the baseline, and `base` is the distance between those origins.
    const presentation::GlyphMetrics* capitalA = latin.Glyph(U'A');
    if (capitalA == nullptr)
    {
        Check(false, "the Latin atlas has no 'A'");
    }
    else
    {
        Check(
            capitalA->atlasX == 18 && capitalA->atlasY == 59,
            "'A' is at the wrong place in the page"
        );
        Check(
            capitalA->width == 7 && capitalA->height == 8,
            "'A' has the wrong box"
        );
        Check(
            capitalA->bearingY == 11 - 3,
            "'A' has bearingY " + std::to_string(capitalA->bearingY)
                + ", expected base - yoffset -- the baseline conversion is"
                  " wrong and every glyph will sit at the wrong height"
        );
    }
    // A codepoint the font does not bake must be absent, not a zero box: the
    // atlas contract is that Measure skips what it cannot draw.
    Check(
        latin.Glyph(U'一') == nullptr,
        "the Latin atlas claims a Han glyph it never baked"
    );

    // The page is adopted as the atlas, and coverage came from it. If the
    // alpha channel were read from the wrong place the bitmap would be flat.
    const auto& bitmap = latin.Bitmap();
    Check(
        bitmap.size()
            == static_cast<std::size_t>(latin.Width()) * latin.Height(),
        "the Latin atlas bitmap is the wrong size"
    );
    if (capitalA != nullptr && !bitmap.empty())
    {
        std::uint32_t covered = 0;
        for (std::uint16_t row = 0; row < capitalA->height; ++row)
        {
            for (std::uint16_t column = 0; column < capitalA->width; ++column)
            {
                const std::size_t at =
                    static_cast<std::size_t>(capitalA->atlasY + row)
                        * latin.Width()
                    + capitalA->atlasX + column;
                covered += bitmap[at] != 0 ? 1u : 0u;
            }
        }
        // Some of 'A' is ink and some is not. Both halves matter: all-zero
        // means the page was read from the wrong channel or flipped, all-set
        // means the box is not where the descriptor says.
        Check(
            covered > 0 && covered < static_cast<std::uint32_t>(
                capitalA->width * capitalA->height),
            "'A' covers " + std::to_string(covered)
                + " pixels of its box -- the page was read wrong"
        );
    }

    // Layout arithmetic is shared with the TTF path, so this only needs to
    // show the metrics feed it: a wider string measures wider, and measuring
    // uses advances rather than boxes.
    Check(
        latin.Measure("AA") == 2 * capitalA->advance,
        "Measure does not sum the advances the descriptor declared"
    );

    // --- the CJK DDS font, end to end ------------------------------------
    //
    // 24,640 glyphs across several hundred runs, from a BC2 page. This is the
    // case the range grouping exists for.
    presentation::TextAtlas cjk;
    const presentation::TextAtlasStatus cjkStatus = cjk.Load(
        MakeAsset(fonts, "Arial16chi.fnt", "Arial16chi.dds"),
        message
    );
    if (cjkStatus != presentation::TextAtlasStatus::Ok)
    {
        std::cerr << "bitmap font: Arial16chi did not load: " << message
                  << '\n';
        return 4;
    }
    Check(
        cjk.GlyphCount() == 24640u,
        "the CJK atlas holds " + std::to_string(cjk.GlyphCount())
            + " glyphs, expected 24640"
    );
    Check(
        cjk.Width() == 2048 && cjk.Height() == 2048,
        "the CJK atlas adopted the wrong page size"
    );
    for (const char32_t identifier : {0xfab9, 0xcbc8, 0xd0d6})
    {
        Check(
            cjk.GlyphById(identifier) != nullptr,
            "the CJK atlas cannot find an encoded glyph the descriptor bakes"
        );
    }
    Check(
        cjk.Glyph(U'中') == nullptr,
        "the CJK atlas interpreted a Unicode scalar as an encoded glyph identifier"
    );
    Check(cjk.CharacterSet() == "GB2312" && !cjk.UsesUnicodeGlyphIds(), "encoded atlas metadata was lost");
    Check(std::all_of(cjk.Bitmap().begin(), cjk.Bitmap().end(),
        [](std::uint8_t alpha) { return alpha == 0 || alpha == 255; }),
        "bitmap font retained fractional glyph coverage");

    presentation::TextAtlas thin;
    Check(thin.Load(MakeAsset(fonts, "Courier.fnt", "Courier.tga"), message) == presentation::TextAtlasStatus::Ok,
        "thin bitmap glyph page failed to load");
    const auto* underline = thin.Glyph(U'_');
    bool underlineInk = false;
    if (underline)
        for (int row = 0; row < underline->height; ++row)
            for (int column = 0; column < underline->width; ++column)
                underlineInk |= thin.Bitmap()[static_cast<std::size_t>(underline->atlasY + row)
                    * thin.Width() + underline->atlasX + column] == 255;
    Check(underlineInk, "binary coverage erased the thin underline");

    const auto latinAsset = MakeAsset(fonts, "Arial12.fnt", "Arial12.tga");
    const auto reject = [&](const std::string& property, const std::string& value) {
        auto invalid = latinAsset;
        invalid.properties["ink_threshold"] = "128";
        invalid.properties[property] = value;
        presentation::TextAtlas refused;
        Check(refused.Load(invalid, message) == presentation::TextAtlasStatus::AssetInvalid
            && !refused.IsLoaded(), "invalid bitmap setting accepted: " + property + "=" + value);
    };
    reject("ink_threshold", "0");
    reject("ink_threshold", "256");
    reject("ink_threshold_first_row", "128");
    reject("glyph_origin_65", "122,59");
    reject("glyph_origin_65", "18,121");
    reject("glyph_origin_65", "18,59x");
    reject("glyph_origin_65535", "0,0");

    presentation::TextAtlas colored;
    std::vector<std::uint8_t> pixels;
    const auto status = colored.Load(MakeAsset(fonts, "Arial30chir.fnt", "Arial30chir.dds"), message, &pixels);
    Check(status == presentation::TextAtlasStatus::Ok, "colored bitmap page: " + message);
    const auto& coverage = colored.Bitmap();
    Check(pixels.size() == coverage.size() * 4, "bitmap RGBA dimensions do not match coverage");
    bool redGlyph = false;
    for (std::size_t pixel = 0; pixel < coverage.size() && pixel * 4 + 3 < pixels.size(); ++pixel)
    {
        const auto* rgba = pixels.data() + pixel * 4;
        if (rgba[3] != coverage[pixel] || (rgba[3] != 0 && rgba[3] != 255))
        {
            Check(false, "bitmap color changed glyph coverage");
            break;
        }
        if (rgba[3] == 255 && rgba[0] > rgba[1] && rgba[0] > rgba[2]) redGlyph = true;
    }
    Check(redGlyph, "baked red glyphs were reduced to a white mask");

    if (failures != 0)
    {
        std::cerr << "bitmap font: " << failures << " check(s) failed\n";
        return 5;
    }
    std::cout << "bitmap font: passed (Arial12 " << latin.GlyphCount()
              << " glyphs from a TGA page, Arial16chi " << cjk.GlyphCount()
              << " from a BC2 page)\n";
    return 0;
}
