#pragma once

#include <cstdint>
#include <map>
#include <unordered_map>
#include <string>
#include <string_view>
#include <vector>

namespace dillen::hash_register {

// What every stable id was minted from, kept so the engine can say it back.
//
// THE PROBLEM THIS SOLVES. A FrozenRuntimeCatalog carries no canonical names
// at all -- CompiledMechanismLayout has a type id and no name, a compiled
// Definition has ids and nothing else. That is deliberate and right for the
// hot path: after compilation nothing looks a field up by name. But it means
// that once a world is compiled the engine CANNOT NAME ANYTHING. A runtime
// fault, a save that fails validation, a multiplayer desync report -- all of
// them can print 64-bit numbers and no more.
//
// THE SECOND PROBLEM. Collision detection today is a linear scan repeated in
// roughly twelve registries, each asking "does another entry share this id
// with a different canonical name?" -- and each covering only itself. Ids
// minted at a call site and never registered anywhere (the parser mints ~174,
// map_mode hashes a relation type out of content text) are checked by nothing
// at all. A hash collision between two authored names would alias two
// definitions silently.
//
// One table answers both. It is keyed by the minted id, so registering a
// second text under an id that already has a different one is a collision and
// is refused -- across every domain at once, including the ids nobody
// registers anywhere else.
//
// IT IS FROZEN, NOT GLOBAL. Unreal's FName is a mutable process-wide table
// with a lock. That shape is wrong here: memo section 3.9 makes determinism a
// property of construction rather than of scheduling, and a table any thread
// may grow during a tick would put a lock -- and an allocation, and an
// ordering -- inside the simulation. This one is built during compilation,
// frozen with the catalog it belongs to, and read-only afterwards, exactly
// like every other registry in the engine.
class SymbolRegistry
{
public:
    enum class InternResult
    {
        // First time this id has been seen.
        Added,
        // Seen before, under the same domain and text. Ordinary: a Package
        // may declare the same symbol in two places and mean one thing.
        Existing,
        // Seen before under a DIFFERENT domain or text. Two distinct symbols
        // minted one id, and everything downstream would treat them as one.
        Collision,
        Frozen
    };

    InternResult Intern(
        std::string_view domain,
        std::string_view text,
        std::uint64_t id
    );

    // The text behind an id, or empty when the id was never interned.
    //
    // Empty is an ordinary answer, not an error: instance and entity ids are
    // derived from an ordinal rather than a symbol and have no text to
    // return. A caller that wants to say "unknown" says it.
    // The returned view points into this registry and is valid as long as
    // it is. Interning after a read may move the storage -- which is only a
    // hazard before Freeze(), because after it nothing can intern.
    std::string_view Text(std::uint64_t id) const noexcept;
    std::string_view Domain(std::uint64_t id) const noexcept;

    // "<domain><text>", or a hexadecimal rendering of the raw id when the
    // symbol is unknown. For diagnostics: the caller gets something printable
    // either way, and the two are distinguishable at a glance.
    std::string Describe(std::uint64_t id) const;
    std::string Describe(
        std::string_view domain,
        std::uint64_t id
    ) const;

    // The id interned for this domain and text, or 0.
    //
    // This is the direction that makes an un-registered lookup detectable: a
    // name read out of content that resolves to nothing is a Package naming
    // something the Ruleset does not have, which today produces an id that
    // simply matches no entry anywhere.
    std::uint64_t Find(
        std::string_view domain,
        std::string_view text
    ) const noexcept;

    void Freeze() noexcept;
    bool IsFrozen() const noexcept;
    std::size_t Size() const noexcept;

    // Every symbol, in ascending id order ONCE FROZEN. Stable across runs
    // because the order is the id's, not insertion's -- a save or a report
    // built from this reads the same on two machines.
    struct Entry
    {
        std::uint64_t id = 0;
        std::string domain;
        std::string text;
    };
    const std::vector<Entry>& Entries() const noexcept;

private:
    const Entry* Lookup(std::uint64_t id) const noexcept;
    const Entry* Lookup(
        std::string_view domain,
        std::uint64_t id
    ) const noexcept;

    // APPENDED in arrival order, and sorted once by Freeze().
    //
    // Two earlier shapes were wrong, and the second one cost a gate run.
    // Keeping an id->index map beside a sorted vector meant repairing every
    // stored index past each insertion point; replacing that map with a
    // binary search kept the vector sorted but left `insert` in the MIDDLE,
    // which is O(n) element moves per symbol. On the 1936 world -- fourteen
    // thousand entity definitions -- it turned a three-minute probe into
    // twenty and still climbing.
    //
    // Appending is O(1) amortised and the single sort is O(n log n). The
    // ascending-id order Entries() promises is a property of a FROZEN
    // registry, and frozen is the only state anything reads it in.
    std::vector<Entry> entries_;
    std::unordered_map<std::uint64_t, std::size_t> byId_;
    // Two transparent ordered maps preserve the domain/text boundary and
    // allow string_view lookup without constructing a temporary string.
    std::map<
        std::string,
        std::map<std::string, std::uint64_t, std::less<>>,
        std::less<>
    > byName_;
    bool frozen_ = false;
};

}
