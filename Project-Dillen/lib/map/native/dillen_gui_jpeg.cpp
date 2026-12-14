#include "masked_sprite.hpp"

#include <memory>
#include <climits>
#include <cstdlib>
#include <cstring>

// Reuse the bundled stb decoder without importing an SDL runtime. This copy
// uses SDL integer aliases; supply their exact-width equivalents locally.
// The original license is retained in lib/SDL/src/video/stb_image.h.
using Uint8 = std::uint8_t;
using Uint16 = std::uint16_t;
using Sint16 = std::int16_t;
using Uint32 = std::uint32_t;
using Sint32 = std::int32_t;
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#define STBI_NO_FAILURE_STRINGS
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "../../SDL/src/video/stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace dillen::desktop::detail {

presentation::MaskedSpriteImage DecodeCompressedSprite(std::istream& input)
{
    presentation::MaskedSpriteImage result;
    result.message = "invalid or unsupported JPEG or PNG frame";
    const std::streamoff size = input.seekg(0, std::ios::end).tellg();
    if (size < 4 || size > 32 * 1024 * 1024) return result;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size)) return result;
    int width = 0, height = 0, components = 0;
    const auto word = [&](std::size_t offset) { return bytes[offset] * 256u + bytes[offset + 1]; };
    if (bytes[0] == 137)
    {
        if (size < 33 || std::memcmp(bytes.data() + 12, "IHDR", 4) != 0) return result;
        width = static_cast<int>((word(16) << 16) | word(18));
        height = static_cast<int>((word(20) << 16) | word(22));
    }
    else if (bytes[0] != 0xff || bytes[1] != 0xd8) return result;
    for (std::size_t offset = 2; width == 0 && offset < bytes.size() && bytes[offset] == 0xff;)
    {
        while (offset < bytes.size() && bytes[offset] == 0xff) ++offset;
        if (offset == bytes.size()) break;
        const auto marker = bytes[offset++];
        if (marker == 0xda || marker == 0xd9 || marker == 0) break;
        if (marker == 1 || (marker >= 0xd0 && marker <= 0xd7)) continue;
        if (bytes.size() - offset < 2) break;
        const auto length = word(offset);
        if (length < 2 || length > bytes.size() - offset) break;
        if (marker >= 0xc0 && marker <= 0xc2)
        {
            if (length < 8 || bytes[offset + 2] != 8 || length != 8u + 3u * bytes[offset + 7]) break;
            height = static_cast<int>(word(offset + 3));
            width = static_cast<int>(word(offset + 5));
            break;
        }
        offset += length;
    }
    if (width <= 0 || height <= 0 || static_cast<std::uint64_t>(width) * height > 4194304) return result;
    const int expectedWidth = width, expectedHeight = height;
    using Pixels = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;
    Pixels pixels(stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()),
        &width, &height, &components, 4), stbi_image_free);
    if (!pixels || expectedWidth != width || expectedHeight != height) return result;
    result.width = static_cast<std::uint32_t>(width);
    result.height = static_cast<std::uint32_t>(height);
    result.rgba.assign(pixels.get(), pixels.get() + static_cast<std::size_t>(width) * height * 4);
    result.message.clear();
    return result;
}

}
