#include "presentation_asset.hpp"

#include "fingerprint_mixer.hpp"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace dillen::presentation_contract {

namespace {

// This fingerprint's own second lane.
//
// The comment that used to sit here said this was "the same FNV-derived mixer
// the Ruleset Fingerprint uses, kept local rather than shared". The intent was
// right and still holds -- the two fingerprints must be free to diverge in
// what they cover -- but the claim was not true: the two second lanes were
// already DIFFERENT arithmetic, and what was actually duplicated was the
// framing. The framing now comes from hash_register; the lane stays here,
// which is where a divergence belongs.
struct PresentationSecondLane
{
    static constexpr std::uint64_t kSeed =
        hash_register::kFingerprintSecondSeed;

    static constexpr std::uint64_t Mix(
        std::uint64_t state,
        unsigned char value
    ) noexcept
    {
        state += value;
        state *= 0x9E3779B97F4A7C15ULL;
        state ^= state >> 29;
        return state;
    }
};

class FingerprintWriter
    : public hash_register::FingerprintMixer<PresentationSecondLane>
{
public:
    PresentationFingerprint Finish() const noexcept
    {
        return {First(), Second()};
    }
};

// Depth and sibling order both enter the hash. Two trees that differ only in
// where a subtree hangs are different presentation identities, and a flat walk
// that ignored the brackets would call them equal.
void WriteNodes(
    FingerprintWriter& writer,
    const std::vector<PresentationAssetNode>& nodes
)
{
    writer.Unsigned(nodes.size());
    for (const PresentationAssetNode& node : nodes)
    {
        writer.Text(node.key);
        writer.Unsigned(node.block ? 1U : 0U);
        writer.Text(node.value);
        WriteNodes(writer, node.children);
    }
}

}

std::string PresentationFingerprint::ToHex() const
{
    std::ostringstream stream;
    stream << std::hex << std::setfill('0')
        << std::setw(16) << high
        << std::setw(16) << low;
    return stream.str();
}

bool operator==(
    PresentationFingerprint first,
    PresentationFingerprint second
) noexcept
{
    return first.high == second.high && first.low == second.low;
}

bool operator!=(
    PresentationFingerprint first,
    PresentationFingerprint second
) noexcept
{
    return !(first == second);
}

PresentationFingerprint ComputePresentationFingerprint(
    std::vector<PresentationAsset> assets
)
{
    if (assets.empty())
    {
        return {};
    }
    // Sorted by canonical name so that source layer order, file system order
    // and load priority cannot move the fingerprint. Two installs that declare
    // the same assets have the same presentation identity however they were
    // assembled.
    std::sort(
        assets.begin(),
        assets.end(),
        [](const PresentationAsset& first, const PresentationAsset& second)
        {
            return first.canonicalName < second.canonicalName;
        }
    );

    FingerprintWriter writer;
    writer.Text("dillen.presentation.fingerprint.v1");
    writer.Unsigned(assets.size());
    for (const PresentationAsset& asset : assets)
    {
        writer.Text(asset.canonicalName);
        writer.Text(asset.kind);
        writer.Text(asset.assetPath);
        // The payload's digest, not the payload. A presentation identity has
        // to change when the bytes behind it change, and hashing a 24 MB
        // raster on every load to discover that would be absurd.
        writer.Text(asset.assetDigest);
        // Requirements are part of the identity: a skin that starts reading a
        // different field is a different skin, even when every byte of its
        // payload is unchanged.
        writer.Unsigned(asset.requirements.size());
        for (const PresentationAssetRequirement& requirement
            : asset.requirements)
        {
            writer.Unsigned(static_cast<std::uint64_t>(requirement.kind));
            writer.Text(requirement.primaryName);
            writer.Text(requirement.secondaryName);
            writer.Text(requirement.fieldName);
            writer.Unsigned(requirement.version);
        }
        // Queries are part of the identity for exactly the reason
        // requirements are: a skin that starts reading a different thing is a
        // different skin. Hashed from the AUTHORED subtree rather than from
        // the parsed binding -- see PresentationAssetQuery::source for why a
        // structural hash of the Semantic IR would rot into silence.
        writer.Unsigned(asset.queries.size());
        for (const PresentationAssetQuery& query : asset.queries)
        {
            writer.Text(query.name);
            WriteNodes(writer, query.source);
        }
        writer.Unsigned(asset.properties.size());
        // std::map iterates in key order, so the property hash is stable
        // without a second sort.
        for (const auto& property : asset.properties)
        {
            writer.Text(property.first);
            writer.Text(property.second);
        }
        WriteNodes(writer, asset.content);
    }
    return writer.Finish();
}

}
