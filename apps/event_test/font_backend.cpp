#include "font_backend.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>

#include "package_content_digest.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

namespace gui = dillen::presentation::gui;
using Asset = dillen::presentation_contract::PresentationAsset;

std::string OutlineKey(const gui::OutlineFontResource& font)
{
    return "outline:" + font.fontName + ":" + std::to_string(font.height) + ":" + font.charset;
}

std::string ReadPayload(const Asset& asset)
{
    std::ifstream input(std::filesystem::path(asset.source.physicalDirectory) / asset.assetPath, std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (!input || dillen::kernel::ComputeContentDigest(bytes) != asset.assetDigest)
        throw std::runtime_error("font request payload missing or digest mismatch: " + asset.canonicalName);
    return bytes;
}

std::vector<char32_t> Repertoire(const Asset& asset, std::string_view extraText)
{
    std::vector<char32_t> result;
    std::istringstream ranges(asset.properties.at("codepoints"));
    std::string range;
    while (std::getline(ranges, range, ','))
    {
        const auto dash = range.find('-');
        if (dash == std::string::npos) throw std::runtime_error("invalid system font codepoint range");
        const auto low = std::stoul(range.substr(0, dash), nullptr, 0);
        const auto high = std::stoul(range.substr(dash + 1), nullptr, 0);
        if (high < low || high > 0xffff || high - low > 100000) throw std::runtime_error("invalid system font repertoire");
        for (auto codepoint = low; codepoint <= high; ++codepoint) result.push_back(static_cast<char32_t>(codepoint));
    }
    const auto dynamic = asset.properties.find("dynamic_repertoire");
    if (dynamic != asset.properties.end() && dynamic->second != "yes" && dynamic->second != "no")
        throw std::runtime_error("invalid system font dynamic_repertoire declaration");
    if (dynamic != asset.properties.end() && dynamic->second == "no") extraText = {};
    for (std::size_t offset = 0; offset < extraText.size();)
    {
        const auto first = static_cast<unsigned char>(extraText[offset++]);
        char32_t scalar = first;
        const unsigned count = first < 0x80 ? 0 : first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (count)
        {
            scalar = first & (0x7f >> (count + 1));
            for (unsigned index = 0; index < count && offset < extraText.size(); ++index)
                scalar = scalar * 64 + (static_cast<unsigned char>(extraText[offset++]) & 0x3f);
        }
        if (scalar >= 32 && scalar <= 0xffff) result.push_back(scalar);
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

#ifdef _WIN32
struct SystemFontMatch
{
    const wchar_t* selected = nullptr;
    bool matched = false;
};

int CALLBACK MatchSystemFont(const LOGFONTW* enumerated, const TEXTMETRICW*, DWORD, LPARAM context)
{
    auto& match = *reinterpret_cast<SystemFontMatch*>(context);
    match.matched = _wcsicmp(enumerated->lfFaceName, match.selected) == 0;
    return match.matched ? 0 : 1;
}

FontPage SystemFont(const gui::OutlineFontResource& declaration, const Asset& asset, std::string_view extraText)
{
    if (ReadPayload(asset) != "dillen.system-font-request.v1\n")
        throw std::runtime_error("unsupported system font request payload");
    if (asset.properties.at("family") != declaration.fontName
        || std::stoi(asset.properties.at("pixel_size")) != declaration.height
        || asset.properties.at("charset") != declaration.charset)
        throw std::runtime_error("system font request does not match the native GFX declaration");
    if ((declaration.charset != "GB2312" && declaration.charset != "ANSI") || declaration.height <= 0)
        throw std::runtime_error("unsupported system font charset or size");
    const BYTE charset = declaration.charset == "ANSI" ? ANSI_CHARSET : GB2312_CHARSET;
    std::wstring family(declaration.fontName.size(), L'\0');
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, declaration.fontName.data(),
        static_cast<int>(declaration.fontName.size()), family.data(), static_cast<int>(family.size()));
    if (length <= 0) throw std::runtime_error("invalid system font family name");
    family.resize(length);
    HDC device = CreateCompatibleDC(nullptr);
    HFONT font = CreateFontW(-declaration.height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        charset, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, DEFAULT_PITCH, family.c_str());
    if (!device || !font)
    {
        if (font) DeleteObject(font);
        if (device) DeleteDC(device);
        throw std::runtime_error("cannot create the declared system font");
    }
    const auto previous = SelectObject(device, font);
    try
    {
        wchar_t actual[LF_FACESIZE]{};
        GetTextFaceW(device, LF_FACESIZE, actual);
        LOGFONTW requested{};
        requested.lfCharSet = charset;
        family.copy(requested.lfFaceName, std::min(family.size(), std::size_t(LF_FACESIZE - 1)));
        SystemFontMatch match{actual};
        EnumFontFamiliesExW(device, &requested, MatchSystemFont, reinterpret_cast<LPARAM>(&match), 0);
        if (!match.matched)
            throw std::runtime_error("declared system font is unavailable; substitution refused");
        TEXTMETRICW metrics{};
        if (!GetTextMetricsW(device, &metrics)) throw std::runtime_error("system font metrics are unavailable");
        FontPage page;
        page.width = 2048;
        page.height = 2048;
        page.rgba.assign(static_cast<std::size_t>(page.width) * page.height * 4, 0);
        page.metrics = {metrics.tmHeight, metrics.tmAscent};
        int horizontal = 1, vertical = 1, shelfHeight = 0;
        MAT2 identity{};
        identity.eM11.value = identity.eM22.value = 1;
        for (const auto codepoint : Repertoire(asset, extraText))
        {
            const wchar_t character = static_cast<wchar_t>(codepoint);
            WORD index = 0xffff;
            if (GetGlyphIndicesW(device, &character, 1, &index, GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR || index == 0xffff)
                throw std::runtime_error("declared system font has no requested glyph: " + declaration.fontName + " / " + std::to_string(codepoint));
            GLYPHMETRICS glyph{};
            const auto flags = GGO_GLYPH_INDEX | GGO_BITMAP;
            const DWORD size = GetGlyphOutlineW(device, index, flags, &glyph, 0, nullptr, &identity);
            if (size == GDI_ERROR) throw std::runtime_error("system glyph rasterization failed");
            std::vector<std::uint8_t> coverage(size);
            if (size && GetGlyphOutlineW(device, index, flags, &glyph, size, coverage.data(), &identity) == GDI_ERROR)
                throw std::runtime_error("system glyph bitmap is unavailable");
            const int width = size ? static_cast<int>(glyph.gmBlackBoxX) : 0;
            const int height = size ? static_cast<int>(glyph.gmBlackBoxY) : 0;
            if (horizontal + width + 1 > page.width) { horizontal = 1; vertical += shelfHeight + 1; shelfHeight = 0; }
            if (vertical + height + 1 > page.height) throw std::runtime_error("declared system font repertoire exceeds the atlas");
            const int stride = ((width + 31) / 32) * 4;
            if (coverage.size() < static_cast<std::size_t>(stride) * height)
                throw std::runtime_error("system glyph bitmap dimensions exceed its payload");
            for (int row = 0; row < height; ++row)
                for (int column = 0; column < width; ++column)
                {
                    const auto pixel = (static_cast<std::size_t>(vertical + row) * page.width + horizontal + column) * 4;
                    page.rgba[pixel] = page.rgba[pixel + 1] = page.rgba[pixel + 2] = 255;
                    const auto packed = coverage[static_cast<std::size_t>(row) * stride + column / 8];
                    page.rgba[pixel + 3] = (packed & (0x80u >> (column % 8))) ? 255 : 0;
                }
            page.glyphs[codepoint] = {static_cast<std::uint16_t>(horizontal), static_cast<std::uint16_t>(vertical),
                static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height),
                static_cast<std::int16_t>(glyph.gmptGlyphOrigin.x), static_cast<std::int16_t>(glyph.gmptGlyphOrigin.y),
                static_cast<std::int16_t>(glyph.gmCellIncX)};
            horizontal += width + 1;
            shelfHeight = std::max(shelfHeight, height);
        }
        SelectObject(device, previous);
        DeleteObject(font);
        DeleteDC(device);
        return page;
    }
    catch (...)
    {
        SelectObject(device, previous);
        DeleteObject(font);
        DeleteDC(device);
        throw;
    }
}
#endif

}

void FontBackend::Load(const std::vector<Asset>& assets, const gui::GuiInterpreter& interpreter,
    const std::set<std::string>& styles, std::string_view extraText)
{
    const auto glyphText = gui::GuiTextGlyphRepertoire(extraText, interpreter);
    pages_.clear();
    for (const auto& style : styles)
    {
        const auto* declared = interpreter.FindBitmapFont(style);
        const auto* outline = declared ? nullptr : interpreter.FindOutlineFont(style);
        const auto name = declared ? declared->fontName : outline ? OutlineKey(*outline) : style;
        if (pages_.count(name)) continue;
        if (outline)
        {
            const auto matches = [&](const auto& candidate) {
                const auto family = candidate.properties.find("family");
                return candidate.kind == "font" && candidate.properties.count("format")
                    && candidate.properties.at("format") == "system" && family != candidate.properties.end()
                    && family->second == outline->fontName && candidate.properties.count("pixel_size")
                    && candidate.properties.at("pixel_size") == std::to_string(outline->height)
                    && candidate.properties.count("charset") && candidate.properties.at("charset") == outline->charset;
            };
            const auto asset = std::find_if(assets.begin(), assets.end(), matches);
            if (asset == assets.end()) throw std::runtime_error("the native outline font has no explicit provider declaration: " + style);
            if (std::count_if(assets.begin(), assets.end(), matches) != 1)
                throw std::runtime_error("the native outline font has ambiguous provider declarations");
#ifdef _WIN32
            pages_.emplace(name, SystemFont(*outline, *asset, glyphText));
#else
            throw std::runtime_error("the declared system font requires an available platform provider");
#endif
            continue;
        }
        const auto asset = std::find_if(assets.begin(), assets.end(), [&](const auto& candidate) {
            return candidate.kind == "font" && std::filesystem::path(candidate.assetPath).stem().string() == name;
        });
        if (asset == assets.end()) throw std::runtime_error("native bitmap font payload missing: " + name);
        FontPage page;
        page.bitmap = std::make_unique<dillen::presentation::TextAtlas>();
        std::string message;
        if (page.bitmap->Load(*asset, message) != dillen::presentation::TextAtlasStatus::Ok) throw std::runtime_error(message);
        page.width = page.bitmap->Width();
        page.height = page.bitmap->Height();
        page.metrics = {page.bitmap->LineHeight(), page.bitmap->Ascender()};
        page.rgba.resize(page.bitmap->Bitmap().size() * 4);
        for (std::size_t pixel = 0; pixel < page.bitmap->Bitmap().size(); ++pixel)
        {
            page.rgba[pixel * 4] = page.rgba[pixel * 4 + 1] = page.rgba[pixel * 4 + 2] = 255;
            page.rgba[pixel * 4 + 3] = page.bitmap->Bitmap()[pixel];
        }
        pages_.emplace(name, std::move(page));
    }
}

gui::GuiFontSource FontBackend::Source()
{
    gui::GuiFontSource source;
    source.face = [this](std::string_view name, std::string& face, gui::GuiFontFace& metrics) {
        const auto found = pages_.find(std::string(name));
        if (found == pages_.end()) return false;
        face = name;
        metrics = found->second.metrics;
        return true;
    };
    source.outlineFace = [resolve = source.face](const auto& declaration, auto& face, auto& metrics) {
        return resolve(OutlineKey(declaration), face, metrics);
    };
    source.glyph = [this](std::string_view face, char32_t codepoint) -> const gui::GuiGlyphBox* {
        const auto found = pages_.find(std::string(face));
        if (found == pages_.end()) return nullptr;
        auto& page = found->second;
        const auto cached = page.glyphs.find(codepoint);
        if (cached != page.glyphs.end()) return &cached->second;
        if (!page.bitmap) return nullptr;
        auto identifier = codepoint;
        if (!page.bitmap->UsesUnicodeGlyphIds())
        {
#ifdef _WIN32
            if (page.bitmap->CharacterSet() != "GB2312" || codepoint > 0xffff) return nullptr;
            const wchar_t character = static_cast<wchar_t>(codepoint);
            char bytes[2]{};
            BOOL substituted = FALSE;
            const int count = WideCharToMultiByte(936, WC_NO_BEST_FIT_CHARS, &character, 1, bytes, 2, nullptr, &substituted);
            if (count <= 0 || substituted) return nullptr;
            identifier = static_cast<unsigned char>(bytes[0]);
            if (count == 2) identifier |= static_cast<unsigned char>(bytes[1]) << 8;
#else
            return nullptr;
#endif
        }
        const auto* glyph = page.bitmap->GlyphById(identifier);
        if (!glyph) return nullptr;
        const auto inserted = page.glyphs.emplace(codepoint, gui::GuiGlyphBox{glyph->atlasX, glyph->atlasY,
            glyph->width, glyph->height, glyph->bearingX, glyph->bearingY, glyph->advance});
        return &inserted.first->second;
    };
    return source;
}
