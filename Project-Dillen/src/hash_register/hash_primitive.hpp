#pragma once

#include <cstdint>
#include <string_view>

namespace dillen::hash_register {

// The one place the engine's identity hash is implemented.
//
// It was five places. `kernel/mechanism_ids.cpp` had the domain-prefixed
// version, `presentation_schema.cpp` and `frozen_presentation_catalog.cpp`
// each had the same FNV-1a with the prefix removed, and nine functions under
// `compatibility/hoi3/content/` had it again with three different ideas about
// domain separation and no zero guard at all. Five copies of an arithmetic
// that must never change is five chances for one of them to change.
//
// WHAT THIS MODULE IS AND IS NOT. It owns the ARITHMETIC, not the POLICY.
// What gets mixed, in what order, under which domain tag, and whether the
// result is allowed to move between releases are decisions that belong to the
// caller and differ between them -- presentation_asset.cpp already carries a
// reasoned note that the Ruleset and Presentation fingerprints "must be free
// to diverge in what they cover without one dragging the other along", and
// that reasoning survives this move intact. Sharing a mixer is not sharing a
// contract.
//
// THE VALUES ARE FROZEN. runtime_save_codec writes `id.value` straight into
// the save image, so every number these functions produce is a persisted
// contract. tests/stable_identity_golden_probe.cpp records all of them and
// has no capture flag on purpose: changing one is a decision that existing
// saves no longer load, not a refactor.

inline constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
inline constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

// FNV-1a, one byte at a time.
constexpr std::uint64_t MixByte(
    std::uint64_t hash,
    unsigned char value
) noexcept
{
    hash ^= value;
    hash *= kFnvPrime;
    return hash;
}

constexpr std::uint64_t MixBytes(
    std::uint64_t hash,
    std::string_view bytes
) noexcept
{
    for (const char character : bytes)
    {
        hash = MixByte(hash, static_cast<unsigned char>(character));
    }
    return hash;
}

// Little-endian, eight bytes, always -- including the zero bytes of a small
// value. Dropping them would make 0x01 and 0x0100 mix identically once the
// leading zeros were gone, and two ordinals that differ only in width are
// exactly what a composite id is built out of.
constexpr std::uint64_t MixUnsigned(
    std::uint64_t hash,
    std::uint64_t value
) noexcept
{
    for (int index = 0; index < 8; ++index)
    {
        hash = MixByte(hash, static_cast<unsigned char>(value & 0xFFU));
        value >>= 8U;
    }
    return hash;
}

// Maps the one value an id may not take onto its neighbour.
//
// Every StrongId in the engine treats 0 as "unset", so a symbol that happened
// to hash to zero would mint an id that `operator bool` reports as absent --
// a definition that exists and reads as missing. The kernel and presentation
// hashes have always done this; the nine HOI3 ones do not, which is a latent
// bug rather than a deliberate difference.
constexpr std::uint64_t Finish(std::uint64_t hash) noexcept
{
    return hash == 0 ? 1 : hash;
}

// A domain-tagged symbol hash: the shape the kernel's identities use.
//
// The domain is mixed BEFORE the text, and that order is load-bearing for
// every value in the golden table. An empty domain reproduces the untagged
// hash presentation and HOI3 use today.
constexpr std::uint64_t HashSymbol(
    std::string_view domain,
    std::string_view text
) noexcept
{
    return Finish(MixBytes(MixBytes(kFnvOffset, domain), text));
}

}
