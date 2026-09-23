// Every integrity value the engine computes, pinned before its arithmetic
// moves.
//
// The companion to stable_identity_golden_probe, and deliberately a SEPARATE
// probe rather than more rows in that one. Identity and integrity are
// different contracts: an id says what a thing IS and lives in the world
// state, a digest says whether two things are the SAME and lives in the
// Package Lock, the save header and -- eventually -- a desync report. Pinning
// them in one table would invite sharing their implementation, which is the
// mistake this whole exercise exists to avoid.
//
// These values are persisted too. A Package Lock entry carries a content
// digest and a save carries a Ruleset Fingerprint, so a changed number here
// means Packages that no longer verify and saves that no longer load. There
// is no capture flag, for the same reason the identity golden has none.
//
// THE SHA-256 ROWS ARE NOT SELF-CAPTURED. They are checked against the
// published digests of "" and "abc" -- values that exist independently of
// this codebase. A self-captured digest only proves the implementation did
// not change; these prove it was right in the first place, which is a
// different and better claim.
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#include "package_content_digest.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "presentation_asset.hpp"
#include "ruleset.hpp"
#include "ruleset_fingerprint.hpp"
#include "source_lock.hpp"
#include "source_provenance.hpp"

namespace {

using namespace dillen;
using namespace dillen::kernel;
using namespace dillen::presentation_contract;

int failures = 0;
int pinned = 0;
bool sawMismatch = false;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "content digest: " << what << '\n';
        ++failures;
    }
}

void PinText(
    const char* label,
    const std::string& actual,
    const std::string& expected
)
{
    ++pinned;
    if (actual == expected)
    {
        return;
    }
    ++failures;
    sawMismatch = true;
    std::cerr << "content digest: '" << label << "' moved\n"
              << "      recorded " << expected << "\n"
              << "      now      " << actual << '\n';
}

void PinFingerprint(
    const char* label,
    std::uint64_t high,
    std::uint64_t low,
    std::uint64_t expectedHigh,
    std::uint64_t expectedLow
)
{
    ++pinned;
    if (high == expectedHigh && low == expectedLow)
    {
        return;
    }
    ++failures;
    sawMismatch = true;
    char line[200];
    std::snprintf(
        line,
        sizeof(line),
        "    0x%016llXULL, 0x%016llXULL);",
        static_cast<unsigned long long>(high),
        static_cast<unsigned long long>(low)
    );
    std::cerr << "content digest: '" << label << "' moved\n"
              << "      " << line << '\n';
}

PresentationAsset Asset(std::string name, std::string kind)
{
    PresentationAsset asset;
    asset.canonicalName = std::move(name);
    asset.kind = std::move(kind);
    return asset;
}

}

int main()
{
    // --- SHA-256, against published values --------------------------------
    //
    // Not our numbers. If the implementation were subtly wrong these would
    // have been wrong from the first commit, and no amount of self-capture
    // would ever have said so.
    PinText(
        "sha256_empty",
        ComputeContentDigest(""),
        "e3b0c44298fc1c149afbf4c8996fb924"
        "27ae41e4649b934ca495991b7852b855");
    PinText(
        "sha256_abc",
        ComputeContentDigest("abc"),
        "ba7816bf8f01cfea414140de5dae2223"
        "b00361a396177a9cb410ff61f20015ad");
    // A message long enough to cross the 55-byte boundary where SHA-256 needs
    // a second padding block. The two rows above never exercise that path,
    // and a length or padding bug lives exactly there.
    PinText(
        "sha256_two_blocks",
        ComputeContentDigest(
            "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
        "248d6a61d20638b8e5c026930c3e6039"
        "a33ce45964ff2167f6ecedd419db06c1");

    // --- the Package content digest: our framing over SHA-256 -------------
    {
        const std::string a = "alpha";
        const std::string b = "beta";
        PinText(
            "package_digest",
            ComputePackageContentDigest({{"one.ddefinition", a},
                                         {"two.ddefinition", b}}),
            "87388cff38486365cde77a6a84176fad"
            "4676b5d96f0e36446a8a75a19329afa4");
        // The framing has to make the PATHS matter, not only the bytes. Two
        // Packages with the same content under different names are different
        // Packages, and a digest that said otherwise would let one verify as
        // the other.
        Check(ComputePackageContentDigest({{"one.ddefinition", a}})
                != ComputePackageContentDigest({{"two.ddefinition", a}}),
            "the Package digest ignores the virtual path");
        // And the SPLIT has to matter: one source of "alphabeta" is not two
        // sources of "alpha" and "beta". Without length framing it would be
        // the same byte stream.
        Check(ComputePackageContentDigest({{"one.ddefinition", a},
                                           {"two.ddefinition", b}})
                != ComputePackageContentDigest({{"one.ddefinition",
                                                 std::string("alphabeta")}}),
            "the Package digest ignores where one source ends and the next "
            "begins");
    }

    // --- the Ruleset Fingerprint: inside the determinism closure ----------
    {
        RulesetDefinition ruleset;
        ruleset.id = StableRulesetId("dillen.golden.fingerprint");
        ruleset.canonicalName = "dillen.golden.fingerprint";
        ruleset.version = 1;

        // RESOLVED locks. The first version of this probe passed
        // default-constructed ones and pinned the answer -- which is the
        // EMPTY fingerprint, because ComputeRulesetFingerprint refuses an
        // unresolved lock. It would have recorded "0, 0" as the golden
        // value and gone green against any implementation whatsoever.
        PackageManifestRegistry manifests;
        manifests.Freeze();
        PackageLock packageLock;
        PackageLockReport packageReport;
        Check(PackageLockBuilder{}.Resolve(
                  manifests, ruleset, packageLock, packageReport),
            "the Package Lock did not resolve");
        SourceLock sourceLock;
        std::string sourceLockMessage;
        Check(SourceLockBuilder{}.Build({}, sourceLock, sourceLockMessage),
            "the Source Lock did not build");
        const RulesetFingerprint fingerprint =
            ComputeRulesetFingerprint(ruleset, packageLock, sourceLock);
        PinFingerprint(
            "ruleset_fingerprint",
            fingerprint.high,
            fingerprint.low,
            0x84F9BFC87042B756ULL, 0x6D511D64CD33443AULL);
        Check(static_cast<bool>(fingerprint),
            "the Ruleset Fingerprint came back empty");

        source::SourceMap sourceMap;
        const std::string sourceBytes = "definition = fixture\n";
        Check(sourceMap.RegisterDocument({
                  1,
                  source::SourceDocumentKind::Authored,
                  "fixture/source.ddefinition",
                  "fixture-1",
                  source::ComputeSourceContentDigest(sourceBytes),
                  static_cast<std::uint64_t>(sourceBytes.size())
              }) == source::SourceDocumentRegisterResult::Added,
            "the Source Map fixture did not register");
        SourceLock provenanceLock;
        Check(SourceLockBuilder{}.Build(
                  {}, provenanceLock, sourceLockMessage, &sourceMap),
            "the provenance-bearing Source Lock did not build");
        Check(!provenanceLock.SourceMapDigest().empty(),
            "the Source Lock dropped the Source Map digest");
        Check(ComputeRulesetFingerprint(
                  ruleset, packageLock, provenanceLock) != fingerprint,
            "the Ruleset Fingerprint ignores Source Map provenance");

        // An unresolved lock has no identity, and saying so is the contract
        // rather than an accident. Pinned because the probe itself fell for
        // it once.
        Check(!ComputeRulesetFingerprint(
                  ruleset, PackageLock{}, SourceLock{}),
            "an unresolved lock produced a fingerprint");
    }

    // --- the Presentation Fingerprint: outside it -------------------------
    {
        const PresentationFingerprint fingerprint =
            ComputePresentationFingerprint({Asset("dillen.golden.skin",
                                                  "ui_binding")});
        PinFingerprint(
            "presentation_fingerprint",
            fingerprint.high,
            fingerprint.low,
            0xD88C4FB02A5465E3ULL, 0xC4C52719CDC6D95BULL);

        // THE PROPERTY THE SHARED FRAMING PROTECTS.
        //
        // `Text` writes a length before its bytes. Without that, an asset
        // named "ab" of kind "c" and one named "a" of kind "bc" feed the
        // mixer the identical byte stream and fingerprint the same -- two
        // different skins with one identity. This is the check that would
        // catch a refactor that shared the mixer and lost the framing.
        Check(ComputePresentationFingerprint({Asset("ab", "c")})
                != ComputePresentationFingerprint({Asset("a", "bc")}),
            "the Presentation Fingerprint does not length-frame its text, so "
            "two different skins share an identity");
    }

    // --- the two fingerprints are not one ---------------------------------
    //
    // They are separate closures on purpose: a skin must be able to change
    // without moving what a save validates against. Recorded as an assertion
    // because "separate" is a claim about the arithmetic, and the arithmetic
    // is what is about to move into a shared module.
    {
        RulesetDefinition ruleset;
        ruleset.id = StableRulesetId("same");
        ruleset.canonicalName = "same";
        ruleset.version = 1;
        PackageManifestRegistry manifests;
        manifests.Freeze();
        PackageLock packageLock;
        PackageLockReport packageReport;
        PackageLockBuilder{}.Resolve(
            manifests, ruleset, packageLock, packageReport);
        SourceLock sourceLock;
        std::string sourceLockMessage;
        SourceLockBuilder{}.Build({}, sourceLock, sourceLockMessage);
        const RulesetFingerprint first = ComputeRulesetFingerprint(
            ruleset, packageLock, sourceLock);
        const PresentationFingerprint second =
            ComputePresentationFingerprint({Asset("same", "same")});
        Check(first.high != second.high || first.low != second.low,
            "the Ruleset and Presentation fingerprints produced the same "
            "value -- they share a second lane they are supposed to differ "
            "in");
    }

    if (failures != 0)
    {
        if (sawMismatch)
        {
            std::cerr
                << "\ncontent digest: a recorded value moved.\n"
                   "  Package Lock entries and save headers carry these. If "
                   "this was not deliberate, the change that moved them "
                   "breaks Package verification and save loading.\n";
        }
        std::cerr << "content digest: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "content digest: passed (" << pinned
              << " integrity values pinned, three of them against published "
                 "SHA-256 vectors)\n";
    return 0;
}
