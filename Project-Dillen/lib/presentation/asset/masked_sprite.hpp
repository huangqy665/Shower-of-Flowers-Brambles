#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dds_image.hpp"
#include "gui_draw_list.hpp"
#include "package_content_digest.hpp"
#include "tga_image.hpp"

namespace dillen::presentation {

struct MaskedSpriteImage
{
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
    double offsetX = 0.0, offsetY = 0.0;
    std::string message;

    explicit operator bool() const
    {
        const auto pixels = static_cast<std::uint64_t>(width) * height;
        return message.empty() && pixels != 0
            && pixels <= std::numeric_limits<std::size_t>::max() / 4 && rgba.size() == pixels * 4;
    }
};

struct MaskedSpriteEffect
{
    std::string digest;

    bool GreyDown() const
    {
        return digest == "1e23a19d1165058a207f2447b2b433286e3138a87a7f2c00613ca167d2011326";
    }
    explicit operator bool() const
    {
        return GreyDown() || digest == "b921e9516c08b1eded0c8beba7fc93c2f864ba812035d1ed84ca6e91f55f3e08";
    }
};

struct MaskedSpriteOptions
{
    MaskedSpriteEffect effect;
    presentation::gui::GuiVisualState state = presentation::gui::GuiVisualState::Up;
    double rotationRadians = 0.0;
    std::uint64_t maxOutputPixels = 4194304;
};

inline bool CompileMaskedSpriteEffect(std::string_view bytes, MaskedSpriteEffect& effect, std::string& message)
{
    std::string normalized;
    normalized.reserve(bytes.size());
    for (std::size_t index = 0; index < bytes.size(); ++index)
        if (bytes[index] != '\r' || index + 1 == bytes.size() || bytes[index + 1] != '\n')
            normalized.push_back(bytes[index]);
    MaskedSpriteEffect compiled{kernel::ComputeContentDigest(normalized)};
    if (!compiled)
    {
        effect = {};
        message = "gui.masked_effect_unsupported: unimplemented shader source";
        return false;
    }
    effect = std::move(compiled);
    message.clear();
    return true;
}

inline bool LoadMaskedSpriteEffect(const std::filesystem::path& path, MaskedSpriteEffect& effect, std::string& message)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        effect = {};
        message = "gui.masked_effect_missing: " + path.string();
        return false;
    }
    const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (!CompileMaskedSpriteEffect(bytes, effect, message))
    {
        message += ": " + path.string();
        return false;
    }
    return true;
}

using SpriteImageDecoder = MaskedSpriteImage (*)(std::istream&);

inline MaskedSpriteImage LoadMaskedSpriteImage(const std::filesystem::path& path, SpriteImageDecoder decodeImage = nullptr)
{
    const auto reject = [&](const std::string& reason) {
        MaskedSpriteImage result;
        result.message = "gui.masked_image_invalid: " + path.string() + ": " + reason;
        return result;
    };
    const auto accept = [&](auto decoded) {
        MaskedSpriteImage result;
        if (!decoded) return reject(decoded.message);
        result.width = decoded.width;
        result.height = decoded.height;
        result.rgba = std::move(decoded.rgba);
        if (!result) result.message = "gui.masked_image_invalid: " + path.string();
        return result;
    };
    auto extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    if (extension == ".dds")
    {
        auto decoded = presentation::LoadDds(path.string());
        if (decoded.status != DdsStatus::NotDds || !decodeImage) return accept(std::move(decoded));
    }
    if (extension == ".tga" || extension == ".dds" || extension == ".png")
    {
        std::ifstream input(path, std::ios::binary);
        if (!input) return reject("could not open image");
        std::array<std::uint8_t, 8> signature{};
        input.read(reinterpret_cast<char*>(signature.data()), signature.size());
        const bool jpeg = input.gcount() >= 3 && signature[0] == 0xff && signature[1] == 0xd8 && signature[2] == 0xff;
        const bool png = signature == std::array<std::uint8_t, 8>{137, 80, 78, 71, 13, 10, 26, 10};
        input.clear();
        input.seekg(0);
        if (jpeg || png) return decodeImage ? accept(decodeImage(input)) : reject("compressed image decoding is unavailable");
        if (extension != ".tga") return reject("unrecognized image signature");
        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        return accept(presentation::DecodeTga(bytes));
    }
    MaskedSpriteImage result;
    result.message = "gui.masked_image_unsupported: " + path.string();
    return result;
}

namespace masked_sprite_detail {

inline std::array<double, 4> Sample(const MaskedSpriteImage& image, double horizontal, double vertical,
                                  bool wrap, bool linear)
{
    if (!wrap && (horizontal < 0.0 || vertical < 0.0 || horizontal >= image.width || vertical >= image.height))
        return {};
    const auto texel = [&](std::int64_t column, std::int64_t row) {
        const auto resolve = [&](std::int64_t position, std::int64_t extent) {
            return wrap ? (position % extent + extent) % extent : std::clamp(position, std::int64_t{0}, extent - 1);
        };
        const auto offset = (static_cast<std::size_t>(resolve(row, image.height)) * image.width
            + static_cast<std::size_t>(resolve(column, image.width))) * 4;
        std::array<double, 4> colour{};
        for (std::size_t channel = 0; channel < colour.size(); ++channel)
            colour[channel] = image.rgba[offset + channel] / 255.0;
        return colour;
    };
    if (!linear) return texel(static_cast<std::int64_t>(std::floor(horizontal)), static_cast<std::int64_t>(std::floor(vertical)));
    horizontal -= 0.5;
    vertical -= 0.5;
    const auto column = static_cast<std::int64_t>(std::floor(horizontal));
    const auto row = static_cast<std::int64_t>(std::floor(vertical));
    const double fractionX = horizontal - column, fractionY = vertical - row;
    const auto topLeft = texel(column, row), topRight = texel(column + 1, row);
    const auto bottomLeft = texel(column, row + 1), bottomRight = texel(column + 1, row + 1);
    std::array<double, 4> colour{};
    for (std::size_t channel = 0; channel < colour.size(); ++channel)
        colour[channel] = (topLeft[channel] * (1.0 - fractionX) + topRight[channel] * fractionX) * (1.0 - fractionY)
            + (bottomLeft[channel] * (1.0 - fractionX) + bottomRight[channel] * fractionX) * fractionY;
    return colour;
}

}

inline MaskedSpriteImage ComposeMaskedSprite(const MaskedSpriteImage& frame, const MaskedSpriteImage& mask,
                                            const MaskedSpriteImage& source, const MaskedSpriteOptions& options)
{
    const auto fail = [](const std::string& message) { MaskedSpriteImage result; result.message = message; return result; };
    if (!frame) return fail("gui.masked_frame_invalid: " + frame.message);
    if (!mask) return fail("gui.masked_mask_invalid: " + mask.message);
    if (!source) return fail("gui.masked_source_invalid: explicit source image required: " + source.message);
    if (!options.effect) return fail("gui.masked_effect_unsupported: validated effect required");
    if (!std::isfinite(options.rotationRadians)) return fail("gui.masked_rotation_invalid");
    constexpr double halfPi = 1.57079632679489661923;
    const double angle = std::remainder(options.rotationRadians, halfPi * 4);
    const auto quarter = static_cast<int>(std::lround(angle / halfPi));
    if (std::abs(angle - quarter * halfPi) > 0.00001)
        return fail("gui.masked_rotation_unsupported: only native quarter turns are implemented");
    const int turn = (-quarter % 4 + 4) % 4;
    if (turn != 0 && (frame.width != mask.width || frame.height != mask.height))
        return fail("gui.masked_rotation_unsupported: nonzero rotation requires equal frame and mask dimensions");
    const std::uint32_t width = std::max(frame.width, mask.width), height = std::max(frame.height, mask.height);
    const auto pixels = static_cast<std::uint64_t>(width) * height;
    if (pixels > options.maxOutputPixels || pixels > std::numeric_limits<std::size_t>::max() / 4)
        return fail("gui.masked_image_budget_exceeded");
    MaskedSpriteImage result;
    result.width = turn % 2 ? height : width;
    result.height = turn % 2 ? width : height;
    result.offsetX = (static_cast<double>(frame.width) - result.width) * 0.5;
    result.offsetY = (static_cast<double>(frame.height) - result.height) * 0.5;
    result.rgba.resize(static_cast<std::size_t>(pixels) * 4);
    const bool greyDown = options.effect.GreyDown();
    const bool grayscale = options.state == presentation::gui::GuiVisualState::Disabled
        || (greyDown && options.state == presentation::gui::GuiVisualState::Down);
    const double additive = options.state == presentation::gui::GuiVisualState::Over ? 0.1
        : (!greyDown && options.state == presentation::gui::GuiVisualState::Down ? -0.1 : 0.0);
    for (std::uint32_t row = 0; row < height; ++row)
        for (std::uint32_t column = 0; column < width; ++column)
        {
            const double maskX = column + 0.5 - (static_cast<double>(width) - mask.width) * 0.5;
            const double maskY = row + 0.5 - (static_cast<double>(height) - mask.height) * 0.5;
            const auto cutout = masked_sprite_detail::Sample(mask, maskX, maskY, false, !greyDown);
            auto flag = masked_sprite_detail::Sample(source, maskX * source.width / mask.width,
                maskY * source.height / mask.height, true, !greyDown);
            if (grayscale)
            {
                const double grey = flag[0] * 0.212671 + flag[1] * 0.715160 + flag[2] * 0.072169;
                flag[0] = grey; flag[1] = grey; flag[2] = grey;
            }
            const auto border = masked_sprite_detail::Sample(frame,
                column + 0.5 - (static_cast<double>(width) - frame.width) * 0.5,
                row + 0.5 - (static_cast<double>(height) - frame.height) * 0.5, false, true);
            const double behind = cutout[3] * (1.0 - border[3]);
            const double alpha = border[3] + behind;
            std::uint32_t targetX = column, targetY = row;
            if (turn == 1) { targetX = height - 1 - row; targetY = column; }
            else if (turn == 2) { targetX = width - 1 - column; targetY = height - 1 - row; }
            else if (turn == 3) { targetX = row; targetY = width - 1 - column; }
            const auto offset = (static_cast<std::size_t>(targetY) * result.width + targetX) * 4;
            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const double colour = alpha > 0.0
                    ? (border[channel] * border[3] + std::clamp(flag[channel] + additive, 0.0, 1.0) * behind) / alpha : 0.0;
                result.rgba[offset + channel] = static_cast<std::uint8_t>(std::lround(std::clamp(colour, 0.0, 1.0) * 255.0));
            }
            result.rgba[offset + 3] = static_cast<std::uint8_t>(std::lround(std::clamp(alpha, 0.0, 1.0) * 255.0));
        }
    return result;
}

}
