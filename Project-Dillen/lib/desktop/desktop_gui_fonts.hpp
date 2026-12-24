#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef FindWindow
#elif __has_include(<iconv.h>)
#include <iconv.h>
#endif

#include "desktop_gui_textures.hpp"
#include "gui_text_layout.hpp"
#include "package_content_digest.hpp"
#include "text_atlas.hpp"

namespace dillen::desktop::detail {

using FontAsset = presentation_contract::PresentationAsset;

inline char32_t BitmapGlyphId(const presentation::TextAtlas& atlas, char32_t codepoint)
{
    if (atlas.UsesUnicodeGlyphIds() || codepoint < 128) return codepoint;
    if (atlas.CharacterSet() != "GB2312" || codepoint > 0xffff) return 0;
    char bytes[2]{};
#ifdef _WIN32
    const wchar_t wide = static_cast<wchar_t>(codepoint);
    BOOL substituted = FALSE;
    if (WideCharToMultiByte(936, WC_NO_BEST_FIT_CHARS, &wide, 1, bytes, 2, nullptr, &substituted) != 2
        || substituted) return 0;
#elif __has_include(<iconv.h>)
    auto conversion = iconv_open("CP936", "UTF-32LE");
    if (conversion == (iconv_t)-1) return 0;
    char encoded[4]{static_cast<char>(codepoint), static_cast<char>(codepoint >> 8), 0, 0};
    char* input = encoded;
    char* output = bytes;
    std::size_t remaining = sizeof(encoded), space = sizeof(bytes);
    const auto converted = iconv(conversion, &input, &remaining, &output, &space);
    iconv_close(conversion);
    if (converted != 0 || remaining || space) return 0;
#else
    return 0;
#endif
    return static_cast<unsigned char>(bytes[0]) | (static_cast<unsigned char>(bytes[1]) << 8);
}

#ifdef _WIN32
class OutlinePage
{
public:
    ~OutlinePage()
    {
        if (previous_ && previous_ != HGDI_ERROR) SelectObject(device_, previous_);
        if (font_) DeleteObject(font_);
        if (device_) DeleteDC(device_);
    }

    void Open(const FontAsset& asset, const gui::OutlineFontResource& style, gui::GuiFontFace& metrics)
    {
        std::ifstream input(fs::path(asset.source.physicalDirectory) / asset.assetPath, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        if (!input || bytes != "dillen.system-font-request.v1\n" || kernel::ComputeContentDigest(bytes) != asset.assetDigest)
            throw std::runtime_error("invalid system font request: " + asset.canonicalName);
        if (style.height <= 0 || style.height > 512 || (style.charset != "GB2312" && style.charset != "ANSI"))
            throw std::runtime_error("unsupported native font size or charset: " + style.name);
        const auto dynamic = asset.properties.find("dynamic_repertoire");
        if (dynamic != asset.properties.end() && dynamic->second != "yes" && dynamic->second != "no")
            throw std::runtime_error("invalid dynamic_repertoire: " + asset.canonicalName);
        if (dynamic != asset.properties.end() && dynamic->second == "no")
        {
            std::istringstream intervals(asset.properties.at("codepoints"));
            std::string range;
            while (std::getline(intervals, range, ','))
            {
                const auto dash = range.find('-');
                if (dash == std::string::npos) throw std::runtime_error("invalid font repertoire: " + range);
                const auto first = std::stoul(range.substr(0, dash), nullptr, 0);
                const auto last = std::stoul(range.substr(dash + 1), nullptr, 0);
                if (last < first || last > 0xffff) throw std::runtime_error("invalid font repertoire: " + range);
                ranges_.emplace_back(first, last);
            }
            restricted_ = true;
        }
        const auto mode = asset.properties.find("raster_mode");
        if (mode != asset.properties.end() && mode->second != "monochrome" && mode->second != "grayscale")
            throw std::runtime_error("invalid raster_mode: " + asset.canonicalName);
        monochrome_ = mode != asset.properties.end() && mode->second == "monochrome";
        LOGFONTW request{};
        request.lfHeight = -style.height;
        request.lfWeight = FW_NORMAL;
        request.lfQuality = monochrome_ ? NONANTIALIASED_QUALITY : ANTIALIASED_QUALITY;
        request.lfCharSet = style.charset == "GB2312" ? GB2312_CHARSET : ANSI_CHARSET;
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, style.fontName.c_str(), -1, request.lfFaceName, LF_FACESIZE))
            throw std::runtime_error("invalid native font family: " + style.fontName);
        device_ = CreateCompatibleDC(nullptr);
        font_ = CreateFontIndirectW(&request);
        if (!device_ || !font_) throw std::runtime_error("cannot open native font: " + style.fontName);
        previous_ = SelectObject(device_, font_);
        if (!previous_ || previous_ == HGDI_ERROR) throw std::runtime_error("cannot select native font: " + style.fontName);
        wchar_t actual[LF_FACESIZE]{};
        if (!GetTextFaceW(device_, LF_FACESIZE, actual)) throw std::runtime_error("cannot identify selected font");
        FontMatch match{actual, false};
        EnumFontFamiliesExW(device_, &request, MatchFont, reinterpret_cast<LPARAM>(&match), 0);
        TEXTMETRICW native{};
        if (!match.matched || !GetTextMetricsW(device_, &native))
            throw std::runtime_error("declared font family is unavailable: " + style.fontName);
        metrics = {static_cast<int>(native.tmHeight), static_cast<int>(native.tmAscent)};
        const auto palette = asset.properties.find("colorcodes_from");
        if (palette != asset.properties.end()) metrics.colorCodesFrom = palette->second;
    }

    bool Glyph(char32_t codepoint, gui::GuiGlyphBox& box)
    {
        if (codepoint > 0xffff || (restricted_ && std::none_of(ranges_.begin(), ranges_.end(), [&](auto range) {
            return codepoint >= range.first && codepoint <= range.second;
        }))) return false;
        const wchar_t character = static_cast<wchar_t>(codepoint);
        WORD index;
        if (GetGlyphIndicesW(device_, &character, 1, &index, GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR || index == 0xffff)
            return false;
        MAT2 identity{};
        identity.eM11.value = identity.eM22.value = 1;
        GLYPHMETRICS glyph{};
        const auto flags = GGO_GLYPH_INDEX | (monochrome_ ? GGO_BITMAP : GGO_GRAY8_BITMAP);
        const DWORD size = GetGlyphOutlineW(device_, index, flags, &glyph, 0, nullptr, &identity);
        if (size == GDI_ERROR) throw std::runtime_error("cannot rasterize native glyph");
        const int width = size ? static_cast<int>(glyph.gmBlackBoxX) : 0;
        const int height = size ? static_cast<int>(glyph.gmBlackBoxY) : 0;
        const int rowBytes = monochrome_ ? (width + 7) / 8 : width;
        const int stride = (rowBytes + 3) & ~3;
        if (width < 0 || height < 0 || width + 2 > Width || static_cast<std::uint64_t>(stride) * height > size)
            throw std::runtime_error("invalid native glyph dimensions");
        if (penX_ + width + 1 > Width) { penX_ = 1; penY_ += shelf_ + 1; shelf_ = 0; }
        if (penY_ + height + 1 > 8192) throw std::runtime_error("native glyph atlas exhausted");
        while (penY_ + height + 1 > height_) height_ *= 2;
        rgba_.resize(static_cast<std::size_t>(Width) * height_ * 4);
        std::vector<std::uint8_t> coverage(size);
        if (size && GetGlyphOutlineW(device_, index, flags, &glyph, size, coverage.data(), &identity) == GDI_ERROR)
            throw std::runtime_error("cannot read native glyph coverage");
        for (int row = 0; row < height; ++row)
            for (int column = 0; column < width; ++column)
            {
                auto* pixel = &rgba_[(static_cast<std::size_t>(penY_ + row) * Width + penX_ + column) * 4];
                pixel[0] = pixel[1] = pixel[2] = 255;
                pixel[3] = monochrome_
                    ? ((coverage[row * stride + column / 8] & (0x80 >> (column % 8))) ? 255 : 0)
                    : static_cast<std::uint8_t>(std::min(255, coverage[row * stride + column] * 255 / 64));
            }
        box = {static_cast<std::uint16_t>(penX_), static_cast<std::uint16_t>(penY_),
            static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height),
            static_cast<std::int16_t>(glyph.gmptGlyphOrigin.x), static_cast<std::int16_t>(glyph.gmptGlyphOrigin.y), glyph.gmCellIncX};
        penX_ += width + 1;
        shelf_ = std::max(shelf_, height);
        dirty_ = true;
        return true;
    }

    void Flush(GuiTextures& textures, const std::string& key)
    {
        if (!dirty_) return;
        textures.Upload(key, Width, height_, rgba_, false);
        dirty_ = false;
    }

private:
    struct FontMatch { const wchar_t* actual; bool matched; };
    static int CALLBACK MatchFont(const LOGFONTW* font, const TEXTMETRICW*, DWORD, LPARAM data)
    {
        auto& match = *reinterpret_cast<FontMatch*>(data);
        match.matched = _wcsicmp(font->lfFaceName, match.actual) == 0;
        return match.matched ? 0 : 1;
    }
    static constexpr int Width = 1024;
    HDC device_ = nullptr;
    bool monochrome_ = false;
    HFONT font_ = nullptr;
    HGDIOBJ previous_ = nullptr;
    int height_ = 64, penX_ = 1, penY_ = 1, shelf_ = 0;
    bool dirty_ = false;
    bool restricted_ = false;
    std::vector<std::pair<char32_t, char32_t>> ranges_;
    std::vector<std::uint8_t> rgba_;
};
#endif

class GuiFonts
{
public:
    enum class BitmapInk { Coverage, Native };

    GuiFonts(GuiTextures& textures, const std::vector<FontAsset>& assets, const gui::GuiInterpreter& interpreter)
        : textures_(textures)
    {
        for (const auto& asset : assets)
        {
            if (asset.kind != "font") continue;
            const auto format = asset.properties.find("format");
            auto key = "font:" + fs::path(asset.assetPath).stem().u8string();
            if (format != asset.properties.end() && format->second == "system")
                key = OutlineKey(asset.properties.at("family"), asset.properties.at("pixel_size"), asset.properties.at("charset"));
            providers_[key].push_back(asset);
        }
        PrepareBitmaps();
        for (const auto& entry : interpreter.OutlineFonts())
        {
            const auto& style = entry.second;
            const auto key = OutlineKey(style.fontName, std::to_string(style.height), style.charset);
            if (!providers_.count(key) || failures_.count(key) || pages_.count(key)) continue;
            try
            {
                std::string face;
                gui::GuiFontFace metrics;
                Resolve(key, &style, face, metrics);
            }
            catch (const std::bad_alloc&) { throw; }
            catch (const std::exception& error) { failures_.emplace(key, error.what()); }
        }
    }

    gui::GuiFontSource Source(BitmapInk ink = BitmapInk::Coverage)
    {
        gui::GuiFontSource source;
        source.face = [this, ink](std::string_view style, std::string& face, gui::GuiFontFace& metrics) {
            return Resolve("font:" + std::string(style), nullptr, face, metrics, ink);
        };
        source.outlineFace = [this](const gui::OutlineFontResource& style, std::string& face, gui::GuiFontFace& metrics) {
            return Resolve(OutlineKey(style.fontName, std::to_string(style.height), style.charset), &style, face, metrics);
        };
        source.glyph = [this](std::string_view face, char32_t codepoint) -> const gui::GuiGlyphBox* {
            auto& page = *pages_.find(face)->second;
            if (const auto found = page.glyphs.find(codepoint); found != page.glyphs.end()) return &found->second;
            if (page.missing.count(codepoint)) return nullptr;
            gui::GuiGlyphBox box;
            bool found = false;
            if (page.bitmap)
            {
                const auto id = BitmapGlyphId(*page.bitmap, codepoint);
                if (const auto* glyph = id ? page.bitmap->GlyphById(id) : nullptr)
                {
                    box = {glyph->atlasX, glyph->atlasY, glyph->width, glyph->height, glyph->bearingX, glyph->bearingY, glyph->advance};
                    found = true;
                }
            }
#ifdef _WIN32
            else found = page.outline->Glyph(codepoint, box);
#endif
            if (found) return &page.glyphs.emplace(codepoint, box).first->second;
            page.missing.insert(codepoint);
            return nullptr;
        };
        return source;
    }

    void Flush()
    {
#ifdef _WIN32
        for (auto& [key, page] : pages_)
            if (page->outline) page->outline->Flush(textures_, key);
#endif
    }

private:
    struct Bitmap
    {
        presentation::TextAtlas atlas;
        std::vector<std::uint8_t> rgba;
    };
    void PrepareBitmaps()
    {
        using Key = std::tuple<std::string, std::string, std::string, std::map<std::string, std::string>>;
        static std::mutex mutex;
        static std::map<Key, std::weak_ptr<const Bitmap>> prepared;
        const std::lock_guard<std::mutex> guard(mutex);
        for (auto item = prepared.begin(); item != prepared.end();)
            if (item->second.expired()) item = prepared.erase(item);
            else ++item;
        for (const auto& [name, providers] : providers_)
        {
            if (providers.size() != 1 || name.compare(0, 5, "font:") != 0) continue;
            const auto& asset = providers.front();
            auto& cache = prepared[{asset.source.physicalDirectory, asset.assetPath, asset.assetDigest, asset.properties}];
            auto bitmap = cache.lock();
            if (!bitmap)
            {
                auto loaded = std::make_shared<Bitmap>();
                std::string message;
                if (loaded->atlas.Load(asset, message, &loaded->rgba) != presentation::TextAtlasStatus::Ok)
                {
                    failures_.emplace(name, std::move(message));
                    continue;
                }
                bitmap = std::move(loaded);
                cache = bitmap;
            }
            bitmaps_.emplace(name, std::move(bitmap));
        }
    }

    struct Page
    {
        gui::GuiFontFace metrics;
        const presentation::TextAtlas* bitmap = nullptr;
#ifdef _WIN32
        std::unique_ptr<OutlinePage> outline;
#endif
        std::unordered_map<char32_t, gui::GuiGlyphBox> glyphs;
        std::set<char32_t> missing;
    };
    static std::string OutlineKey(const std::string& family, const std::string& height, const std::string& charset)
    {
        return "outline:" + family + ":" + height + ":" + charset;
    }
    bool Resolve(const std::string& providerKey, const gui::OutlineFontResource* style, std::string& face,
        gui::GuiFontFace& metrics, BitmapInk ink = BitmapInk::Coverage)
    {
        const auto key = ink == BitmapInk::Native ? "rgba:" + providerKey : providerKey;
        auto found = pages_.find(key);
        if (found == pages_.end())
        {
            const auto provider = providers_.find(providerKey);
            if (provider == providers_.end()) return false;
            if (provider->second.size() != 1) throw std::runtime_error("ambiguous native font provider: " + key);
            if (const auto failed = failures_.find(providerKey); failed != failures_.end())
                throw std::runtime_error(failed->second);
            auto storage = std::make_unique<Page>();
            auto& page = *storage;
            if (style)
            {
#ifdef _WIN32
                page.outline = std::make_unique<OutlinePage>();
                page.outline->Open(provider->second.front(), *style, page.metrics);
#else
                throw std::runtime_error("native system font provider unavailable: " + key);
#endif
            }
            else
            {
                const auto& bitmap = *bitmaps_.at(providerKey);
                page.bitmap = &bitmap.atlas;
                page.metrics = {page.bitmap->LineHeight(), page.bitmap->Ascender()};
                if (ink == BitmapInk::Native && !bitmap.rgba.empty())
                    textures_.Upload(key, page.bitmap->Width(), page.bitmap->Height(), bitmap.rgba, false);
                else
                {
                    const auto& mask = page.bitmap->Bitmap();
                    std::vector<std::uint8_t> rgba(mask.size() * 4, 255);
                    for (std::size_t pixel = 0; pixel < mask.size(); ++pixel) rgba[pixel * 4 + 3] = mask[pixel];
                    textures_.Upload(key, page.bitmap->Width(), page.bitmap->Height(), rgba, false);
                }
            }
            found = pages_.emplace(key, std::move(storage)).first;
        }
        face = key;
        metrics = found->second->metrics;
        return true;
    }
    GuiTextures& textures_;
    std::map<std::string, std::vector<FontAsset>> providers_;
    std::map<std::string, std::shared_ptr<const Bitmap>> bitmaps_;
    std::map<std::string, std::string> failures_;
    std::map<std::string, std::unique_ptr<Page>, std::less<>> pages_;
};

}
