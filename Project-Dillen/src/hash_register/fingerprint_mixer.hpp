#pragma once

#include <cstdint>
#include <string_view>

#include "hash_primitive.hpp"

namespace dillen::hash_register {

// The framing a fingerprint is built out of -- shared -- over a second lane
// each fingerprint supplies for itself.
//
// WHAT WAS ACTUALLY DUPLICATED, AND WHAT WAS NOT. The Ruleset and
// Presentation fingerprints each carried a `FingerprintWriter`, and the
// comment on the second said it was "the same FNV-derived mixer the Ruleset
// Fingerprint uses, kept local rather than shared". It was not the same
// mixer. They share their seeds, their framing, their first lane and their
// zero guards, and differ in exactly one thing -- the per-byte arithmetic of
// the SECOND lane:
//
//     Ruleset:       second ^= byte + 0x9D;  second *= 14029467366897019727
//     Presentation:  second += byte;         second *= 0x9E3779B97F4A7C15
//
// So the duplication was the framing, and the framing is where a bug would
// actually live. `Text` writes a LENGTH before its bytes; without that, an
// asset named "ab" of kind "c" and one named "a" of kind "bc" feed the mixer
// the same byte stream and fingerprint identically. One of the two copies
// losing that would produce a fingerprint that still looks like a
// fingerprint.
//
// WHAT IS NOT SHARED, ON PURPOSE. presentation_asset.cpp carries a reasoned
// note that the two fingerprints "must be free to diverge in what they cover
// without one dragging the other along" -- a skin must be able to change
// without moving what a save validates against. That reasoning is correct and
// survives this: the second lane, the version tag and the coverage all stay
// with the caller. Only the arithmetic nobody should have two of moves here.
template <class SecondLane>
class FingerprintMixer
{
public:
    // Length-prefixed. The prefix is the whole reason two fingerprints cannot
    // be confused by re-splitting the same characters across fields.
    void Text(std::string_view text)
    {
        Unsigned(text.size());
        for (const char character : text)
        {
            Byte(static_cast<unsigned char>(character));
        }
    }

    // Eight bytes, little-endian, always -- including a small value's leading
    // zeros, so 0x01 and 0x0100 stay distinguishable.
    void Unsigned(std::uint64_t value)
    {
        for (int index = 0; index < 8; ++index)
        {
            Byte(static_cast<unsigned char>(value & 0xFFU));
            value >>= 8U;
        }
    }

    // Both lanes carry the same zero guard every identity in the engine has:
    // a fingerprint of zero would read as "no fingerprint".
    std::uint64_t First() const noexcept { return Finish(first_); }
    std::uint64_t Second() const noexcept { return Finish(second_); }

private:
    void Byte(unsigned char value)
    {
        first_ = MixByte(first_, value);
        second_ = SecondLane::Mix(second_, value);
    }

    std::uint64_t first_ = kFnvOffset;
    std::uint64_t second_ = SecondLane::kSeed;
};

// The seed both fingerprints start their second lane from. Shared because
// they do share it; the per-byte arithmetic below is what they do not.
inline constexpr std::uint64_t kFingerprintSecondSeed =
    kFnvPrime ^ 0x9E3779B97F4A7C15ULL;

}
