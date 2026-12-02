#pragma once

#include <cstdint>
#include <istream>
#include <string>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_surface.h>

#include "masked_sprite.hpp"

namespace dillen::apps {

inline MaskedSpriteImage DecodeSdlSpriteJpeg(std::istream& input)
{
    const auto reject = [](const std::string& message) {
        MaskedSpriteImage result;
        result.message = "JPEG: " + message;
        return result;
    };
    constexpr std::streamoff maxEncodedBytes = 32 * 1024 * 1024;
    constexpr std::uint64_t maxPixels = 4194304;
    const std::streamoff size = input.seekg(0, std::ios::end).tellg();
    if (size < 3 || size > maxEncodedBytes) return reject("invalid or oversized input");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size)))
        return reject("incomplete input");
    if (bytes[0] != 0xff || bytes[1] != 0xd8) return reject("missing start of image");
    const auto read16 = [&](std::size_t offset) -> unsigned {
        return (static_cast<unsigned>(bytes[offset]) << 8) | bytes[offset + 1];
    };
    std::size_t offset = 2;
    while (offset < bytes.size() && bytes[offset] == 0xff)
    {
        while (offset < bytes.size() && bytes[offset] == 0xff) ++offset;
        if (offset == bytes.size()) break;
        const auto marker = bytes[offset++];
        if (marker == 0xda || marker == 0xd9 || marker == 0x00 || marker == 0xd8) break;
        if (marker == 0x01 || (marker >= 0xd0 && marker <= 0xd7)) continue;
        if (bytes.size() - offset < 2) break;
        const auto length = read16(offset);
        if (length < 2 || length > bytes.size() - offset) break;
        if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc)
        {
            if (length < 8 || length != 8u + 3u * bytes[offset + 7]) return reject("invalid frame header");
            if (marker > 0xc2 || bytes[offset + 2] != 8) return reject("unsupported frame encoding");
            const auto height = read16(offset + 3);
            const auto width = read16(offset + 5);
            const auto pixels = static_cast<std::uint64_t>(width) * height;
            if (!pixels || pixels > maxPixels) return reject("invalid or oversized frame dimensions");

            MaskedSpriteImage result;
            result.width = width;
            result.height = height;
            result.rgba.resize(static_cast<std::size_t>(pixels) * 4);
            SDL_ClearError();
            if (!SDL_ConvertPixels(static_cast<int>(width), static_cast<int>(height),
                    SDL_PIXELFORMAT_MJPG, bytes.data(), static_cast<int>(bytes.size()),
                    SDL_PIXELFORMAT_RGBA32, result.rgba.data(), static_cast<int>(width * 4)))
            {
                const char* error = SDL_GetError();
                return reject(error && *error ? error : "SDL could not decode the image");
            }
            return result;
        }
        offset += length;
    }
    return reject("missing or truncated frame header");
}

}
