// The font Package: the corpus font corpus, declared and loadable.
//
// `bitmap_font_probe` proves the FORMAT works by handing TextAtlas a
// hand-built asset. That leaves the other half untested: the files sat outside
// every Package root, so nothing in the repository could reach them and no
// declaration existed to be wrong. This probe drives the declarations --
// Dillen-Game/presentation/fonts, mounted as a real Presentation Package --
// and validates every face the Package declares.
//
// The property worth defending is that the declaration and the bytes agree,
// for all of them, not for the one a probe happened to pick. A digest that
// drifted, a page named for the wrong descriptor, or a face whose page this
// project's decoders cannot read would all be invisible until something drew
// text; here each is a failure with the face's name on it.
//
// The map Package is mounted alongside deliberately. A second Presentation
// Package is the case that has never been exercised -- the asset table is
// flat and shared, so two Packages contributing to it is exactly where a name
// collision or a role mistake would show up.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "package_content_digest.hpp"
#include "standalone_session.hpp"
#include "text_atlas.hpp"

namespace
{
namespace fs = std::filesystem;
using namespace dillen;

const fs::path kGameRoot = "Dillen-Game";
const fs::path kMapContractsRoot = kGameRoot / "map/contracts";
const fs::path kMapMechanismRoot = kGameRoot / "production/map_world";
const fs::path kMapWorldRoot = kGameRoot / "map/world";
const fs::path kMapPresentationRoot = kGameRoot / "presentation/map_world";
const fs::path kFontRoot = kGameRoot / "presentation/fonts";

const std::string kFontPrefix = "dillen.presentation.font.";

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "font package: " << what << '\n';
        ++failures;
    }
}

std::size_t GlyphInk(const presentation::TextAtlas& atlas, char32_t identifier)
{
    const auto* glyph = atlas.GlyphById(identifier);
    if (!glyph || glyph->atlasX + glyph->width > atlas.Width()
        || glyph->atlasY + glyph->height > atlas.Height()) return 0;
    std::size_t count = 0;
    for (std::size_t row = 0; row < glyph->height; ++row)
        for (std::size_t column = 0; column < glyph->width; ++column)
        {
            const auto alpha = atlas.Bitmap()[(glyph->atlasY + row) * atlas.Width() + glyph->atlasX + column];
            Check(alpha == 0 || alpha == 255, "bitmap ink has fractional coverage");
            count += alpha == 255;
        }
    return count;
}

}

int main()
{
    if (!fs::is_directory(kFontRoot / "assets"))
    {
        std::cerr << "font package: cannot find " << kFontRoot.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    host::StandaloneSessionConfig config;
    config.sources.push_back({
        "world_map_contracts", kMapContractsRoot, 0, {}, {}, {}
    });
    config.sources.push_back({
        "world_map_mechanisms", kMapMechanismRoot, 50, {}, {}, {}
    });
    config.sources.push_back({
        "world_map_content", kMapWorldRoot, 100, {}, {}, {}
    });
    config.sources.push_back({
        "world_map_presentation", kMapPresentationRoot, 200, {}, {}, {}
    });
    config.sources.push_back({
        "presentation_fonts", kFontRoot, 210, {}, {}, {}
    });
    config.rulesets.root = {
        kernel::StableRulesetId("dillen.map.world_root"),
        "dillen.map.world_root",
        1
    };
    config.rulesets.requireExplicitPackageRoles = true;

    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << "  " << diagnostic << '\n';
        }
        std::cerr << "font package: the font Package did not load\n";
        return 2;
    }

    // --- what the Package declares ----------------------------------------
    std::vector<const presentation_contract::PresentationAsset*> fonts;
    std::vector<const presentation_contract::PresentationAsset*> systemFonts;
    const presentation_contract::PresentationAsset* mapFont = nullptr;
    for (const presentation_contract::PresentationAsset& asset : session.PresentationAssets())
    {
        if (asset.canonicalName.rfind(kFontPrefix, 0) == 0)
        {
            Check(asset.kind == "font", asset.canonicalName + " is not declared as a font");
            const auto format = asset.properties.find("format");
            if (format == asset.properties.end())
            {
                Check(false, asset.canonicalName + " has no declared font format");
            }
            else if (format->second == "bitmap")
            {
                fonts.push_back(&asset);
            }
            else if (format->second == "system")
            {
                systemFonts.push_back(&asset);
            }
            else
            {
                Check(false, asset.canonicalName + " has unexpected font format: " + format->second);
            }
        }
        else if (asset.canonicalName == "dillen.map.ui_font")
        {
            mapFont = &asset;
        }
    }
    // Every `.fnt` in the corpus has a declaration. Counted rather than
    // sampled: a generator that silently skipped a face would otherwise leave
    // a font that exists on disk and cannot be addressed.
    Check(
        fonts.size() == 44u,
        "the Package declares " + std::to_string(fonts.size())
            + " bitmap faces, expected 44 -- one per descriptor in the corpus"
    );
    std::map<std::string, std::string> systemSizes = {
        {"dillen.presentation.font.event_body", "13"},
        {"dillen.presentation.font.event_province_title", "36"},
        {"dillen.presentation.font.event_title_vertical", "22"},
        {"dillen.presentation.font.leader_skill", "16"}
    };
    Check(systemFonts.size() == systemSizes.size(),
        "the Package declares " + std::to_string(systemFonts.size())
            + " system font requests, expected " + std::to_string(systemSizes.size()));
    for (const auto* asset : systemFonts)
    {
        const auto expected = systemSizes.find(asset->canonicalName);
        Check(expected != systemSizes.end(), asset->canonicalName + " is an unexpected or duplicate system font request");
        if (expected == systemSizes.end()) continue;
        const auto matches = [&](const std::string& property, const std::string& value) {
            const auto found = asset->properties.find(property);
            return found != asset->properties.end() && found->second == value;
        };
        Check(matches("family", "NSimSun"), asset->canonicalName + " does not request the declared NSimSun family");
        Check(matches("charset", "GB2312"), asset->canonicalName + " does not request the declared GB2312 charset");
        Check(matches("pixel_size", expected->second), asset->canonicalName + " does not request pixel_size " + expected->second);
        systemSizes.erase(expected);
        const fs::path request = fs::path(asset->source.physicalDirectory) / asset->assetPath;
        Check(fs::weakly_canonical(request) == fs::weakly_canonical(kFontRoot / "assets/system_font.request"),
            asset->canonicalName + " does not use the native font Package request payload");
        std::ifstream stream(request, std::ios::binary);
        if (!stream)
        {
            Check(false, asset->canonicalName + " cannot open its system font request: " + request.string());
            continue;
        }
        const std::string bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        Check(!stream.bad() && !bytes.empty(), asset->canonicalName + " has an unreadable or empty system font request");
        Check(kernel::ComputeContentDigest(bytes) == asset->assetDigest,
            asset->canonicalName + " system font request content does not match its declared digest");
        Check(bytes == "dillen.system-font-request.v1\n" || bytes == "dillen.system-font-request.v1\r\n",
            asset->canonicalName + " has an invalid system font request payload");
    }
    Check(systemSizes.empty(), "a required native system font request is missing");
    // The map Package's own font is untouched by the new one, and still the
    // other format. Both formats coexisting in one asset table is the thing
    // the two-path design claims.
    Check(mapFont != nullptr, "the map Package's font vanished");
    if (mapFont != nullptr)
    {
        Check(
            mapFont->properties.at("format") == "truetype",
            "the map font is no longer a truetype asset"
        );
    }

    // --- every face loads --------------------------------------------------
    std::size_t totalGlyphs = 0;
    std::size_t fromDds = 0;
    std::size_t fromTga = 0;
    std::map<std::string, std::size_t> glyphCounts;
    for (const presentation_contract::PresentationAsset* asset : fonts)
    {
        Check(
            asset->kind == "font"
                && asset->properties.count("format") != 0
                && asset->properties.at("format") == "bitmap",
            asset->canonicalName + " is not declared as a bitmap font"
        );
        std::string message;
        presentation::TextAtlas atlas;
        const presentation::TextAtlasStatus status =
            atlas.Load(*asset, message);
        if (status != presentation::TextAtlasStatus::Ok)
        {
            Check(false, asset->canonicalName + " did not load: " + message);
            continue;
        }
        const std::string page = asset->properties.at("page_asset");
        const bool isDds = page.size() >= 4
            && (page.compare(page.size() - 4, 4, ".dds") == 0
                || page.compare(page.size() - 4, 4, ".DDS") == 0);
        fromDds += isDds ? 1u : 0u;
        fromTga += isDds ? 0u : 1u;

        // Metrics that have to hold for a face to be usable at all. A
        // descriptor can parse and still be nonsense: a zero line height
        // stacks every line on one, and a baseline outside the line box puts
        // the text somewhere else entirely.
        Check(
            atlas.GlyphCount() > 0,
            asset->canonicalName + " loaded with no glyphs"
        );
        Check(
            atlas.LineHeight() > 0 && atlas.Ascender() > 0
                && atlas.Ascender() <= atlas.LineHeight(),
            asset->canonicalName + " has unusable line metrics"
        );
        Check(
            atlas.Bitmap().size()
                == static_cast<std::size_t>(atlas.Width()) * atlas.Height(),
            asset->canonicalName + " adopted a page of the wrong size"
        );
        // Every box inside its page, checked per face rather than per corpus:
        // a page/descriptor pairing that is off by one file would produce
        // boxes that fit their own descriptor and escape the image they were
        // paired with. That mismatch is precisely what a hand-written
        // declaration gets wrong, and it is what this loop exists for.
        std::size_t escaped = 0;
        std::size_t drawable = 0;
        std::size_t inked = 0;
        for (char32_t codepoint = 0; codepoint <= 0xFFFF; ++codepoint)
        {
            const presentation::GlyphMetrics* glyph = atlas.GlyphById(codepoint);
            if (glyph == nullptr)
            {
                continue;
            }
            if (glyph->atlasX + glyph->width > atlas.Width()
                || glyph->atlasY + glyph->height > atlas.Height())
            {
                ++escaped;
                continue;
            }
            if (glyph->width == 0 || glyph->height == 0)
            {
                continue;
            }
            ++drawable;
            for (std::uint16_t row = 0; row < glyph->height; ++row)
            {
                bool found = false;
                for (std::uint16_t column = 0; column < glyph->width; ++column)
                {
                    const std::size_t at =
                        static_cast<std::size_t>(glyph->atlasY + row)
                            * atlas.Width()
                        + glyph->atlasX + column;
                    if (atlas.Bitmap()[at] != 0)
                    {
                        found = true;
                        break;
                    }
                }
                if (found)
                {
                    ++inked;
                    break;
                }
            }
        }
        Check(
            escaped == 0,
            asset->canonicalName + " has " + std::to_string(escaped)
                + " glyph boxes outside its page -- the descriptor and the"
                  " page it was paired with do not belong together"
        );
        // Nearly every box with an area has ink in it.
        //
        // "At least one" would be satisfied by a page belonging to a
        // DIFFERENT face: the boxes still fit, and some of them would land on
        // ink by luck. What a mispaired page cannot do is put ink under
        // almost all of them, because the two bakes pack their glyphs
        // differently. The margin is for the handful of blank boxes a baker
        // legitimately emits -- a space with a width, a box-drawing character
        // the face left empty.
        Check(
            drawable > 0 && inked * 100 >= drawable * 95,
            asset->canonicalName + ": only " + std::to_string(inked)
                + " of " + std::to_string(drawable)
                + " glyph boxes have ink under them -- the descriptor and its"
                  " page do not belong together"
        );

        if (asset->canonicalName == "dillen.presentation.font.arial16chi")
        {
            Check(GlyphInk(atlas, 0xa4b9) == 62 && GlyphInk(atlas, 0xfab9) == 107
                && GlyphInk(atlas, 0xe5cf) == 105 && GlyphInk(atlas, 0xfdb2) == 100,
                "title glyphs filled their counters or lost strokes");
            Check(GlyphInk(atlas, U'6') == 48, "title ink cutoff leaked into the numeric rows");
            Check(GlyphInk(atlas, U'.') == 4 && GlyphInk(atlas, 0x2e00) == 4,
                "title decimal separator is not using the native ink");
            Check(atlas.Measure("6.32") == 31, "decimal correction changed the original advances");
        }
        if (asset->canonicalName == "dillen.presentation.font.arial14chi")
        {
            Check(GlyphInk(atlas, 0xfab9) == 71 && GlyphInk(atlas, U'.') == 1,
                "normal Chinese glyph or thin punctuation changed");
        }
        totalGlyphs += atlas.GlyphCount();
        glyphCounts[asset->canonicalName] = atlas.GlyphCount();
    }

    // Both page formats are actually represented. If the corpus were all TGA
    // the DDS branch would be unexercised here and nobody would notice.
    Check(fromTga > 0 && fromDds > 0,
        "the Package does not exercise both page formats: "
            + std::to_string(fromTga) + " TGA, "
            + std::to_string(fromDds) + " DDS");

    // Two faces pinned by name, so the counts above cannot drift silently:
    // these are the same two `bitmap_font_probe` drives directly, and the
    // numbers have to survive the trip through the Package declaration.
    Check(
        glyphCounts["dillen.presentation.font.arial12"] == 218u,
        "arial12 came through the Package with "
            + std::to_string(glyphCounts["dillen.presentation.font.arial12"])
            + " glyphs, expected 218"
    );
    Check(
        glyphCounts["dillen.presentation.font.arial16chi"] == 24640u,
        "arial16chi came through the Package with "
            + std::to_string(
                glyphCounts["dillen.presentation.font.arial16chi"])
            + " glyphs, expected 24640"
    );

    // --- the digests are load-bearing, not decoration ----------------------
    //
    // Every declaration above passed its digest. That says nothing until a
    // wrong one is shown to fail: a loader that never compared would pass all
    // 44 exactly the same way.
    if (!fonts.empty())
    {
        presentation_contract::PresentationAsset tampered = *fonts.front();
        tampered.assetDigest =
            "0000000000000000000000000000000000000000000000000000000000000000";
        std::string message;
        presentation::TextAtlas refused;
        Check(
            refused.Load(tampered, message)
                == presentation::TextAtlasStatus::DigestMismatch,
            "a declared descriptor digest is not checked"
        );

        presentation_contract::PresentationAsset swapped = *fonts.front();
        swapped.properties["page_digest"] =
            "0000000000000000000000000000000000000000000000000000000000000000";
        presentation::TextAtlas refusedPage;
        Check(
            refusedPage.Load(swapped, message)
                == presentation::TextAtlasStatus::DigestMismatch,
            "a declared page digest is not checked"
        );

        // The page is the one payload path the PARSER cannot guard -- it comes
        // out of an open property map, so containment is the loader's job.
        // Each spelling is refused separately because the platform that
        // accepts a path is not the platform that authored it: a check that
        // only knew '/' would resolve `..\..\secrets` on Windows.
        for (const char* escape : {
                 "../../../secrets.tga",
                 "..\\..\\secrets.tga",
                 "/etc/passwd",
                 "C:\\Windows\\win.ini"})
        {
            presentation_contract::PresentationAsset climbing = *fonts.front();
            climbing.properties["page_asset"] = escape;
            presentation::TextAtlas refusedPath;
            Check(
                refusedPath.Load(climbing, message)
                    == presentation::TextAtlasStatus::AssetInvalid,
                std::string("page_asset '") + escape
                    + "' was not refused as leaving its Package"
            );
        }
    }

    if (failures != 0)
    {
        std::cerr << "font package: " << failures << " failure(s)\n";
        return 3;
    }
    std::cout << "font package: passed (" << fonts.size() << " bitmap faces, "
              << systemFonts.size() << " system font requests, "
              << fromTga << " TGA pages and " << fromDds << " DDS, "
              << totalGlyphs << " glyphs total)\n";
    return 0;
}
