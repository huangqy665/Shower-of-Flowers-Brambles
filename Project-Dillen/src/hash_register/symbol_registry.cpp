#include "symbol_registry.hpp"

#include <algorithm>
#include <utility>

namespace dillen::hash_register {

namespace {

std::string Hex(std::uint64_t value)
{
    static const char kDigits[] = "0123456789abcdef";
    std::string out = "0x0000000000000000";
    for (int index = 0; index < 16; ++index)
    {
        out[out.size() - 1 - static_cast<std::size_t>(index)] =
            kDigits[(value >> (index * 4)) & 0xFU];
    }
    return out;
}

}

const SymbolRegistry::Entry* SymbolRegistry::Lookup(
    std::uint64_t id
) const noexcept
{
    const auto found = byId_.find(id);
    return found == byId_.end() ? nullptr : &entries_[found->second];
}

const SymbolRegistry::Entry* SymbolRegistry::Lookup(
    std::string_view domain,
    std::uint64_t id
) const noexcept
{
    const Entry* entry = Lookup(id);
    return entry != nullptr && entry->domain == domain ? entry : nullptr;
}

SymbolRegistry::InternResult SymbolRegistry::Intern(
    std::string_view domain,
    std::string_view text,
    std::uint64_t id
)
{
    if (frozen_)
    {
        return InternResult::Frozen;
    }
    const auto domainFound = byName_.find(domain);
    if (domainFound != byName_.end())
    {
        const auto nameFound = domainFound->second.find(text);
        if (nameFound != domainFound->second.end())
        {
            return nameFound->second == id
                ? InternResult::Existing
                : InternResult::Collision;
        }
    }
    const auto found = byId_.find(id);
    if (found != byId_.end())
    {
        const Entry& entry = entries_[found->second];
        // Same id, same symbol: ordinary, and not an error. A Package may
        // name one thing in two files.
        if (entry.domain == domain && entry.text == text)
        {
            return InternResult::Existing;
        }
        // Same id, different symbol. Refused rather than overwritten: which
        // of the two wins would decide which Definition the world actually
        // gets, and picking silently is how one of them disappears.
        return InternResult::Collision;
    }

    Entry entry;
    entry.id = id;
    entry.domain = std::string(domain);
    entry.text = std::string(text);
    // Appended, never inserted in the middle. See the header: an ordered
    // insert here is what turned a three-minute probe into twenty.
    byId_.emplace(id, entries_.size());
    byName_[entry.domain].emplace(entry.text, id);
    entries_.push_back(std::move(entry));
    return InternResult::Added;
}

std::string_view SymbolRegistry::Text(std::uint64_t id) const noexcept
{
    const Entry* entry = Lookup(id);
    return entry == nullptr ? std::string_view{} : entry->text;
}

std::string_view SymbolRegistry::Domain(std::uint64_t id) const noexcept
{
    const Entry* entry = Lookup(id);
    return entry == nullptr ? std::string_view{} : entry->domain;
}

std::string SymbolRegistry::Describe(std::uint64_t id) const
{
    const Entry* entry = Lookup(id);
    return entry == nullptr ? Hex(id) : entry->domain + entry->text;
}

std::string SymbolRegistry::Describe(
    std::string_view domain,
    std::uint64_t id
) const
{
    const Entry* entry = Lookup(domain, id);
    return entry == nullptr ? Hex(id) : entry->domain + entry->text;
}

std::uint64_t SymbolRegistry::Find(
    std::string_view domain,
    std::string_view text
) const noexcept
{
    const auto domainFound = byName_.find(domain);
    if (domainFound == byName_.end())
    {
        return 0;
    }
    const auto found = domainFound->second.find(text);
    return found == domainFound->second.end() ? 0 : found->second;
}

void SymbolRegistry::Freeze() noexcept
{
    if (frozen_)
    {
        return;
    }
    // The one sort, and the one index rebuild. Symbols arrived in whatever
    // order the compiler walked its registries; the ascending-id order
    // Entries() promises exists from here on and not before.
    std::sort(
        entries_.begin(),
        entries_.end(),
        [](const Entry& first, const Entry& second)
        {
            return first.id < second.id;
        }
    );
    byId_.clear();
    byId_.reserve(entries_.size());
    for (std::size_t index = 0; index < entries_.size(); ++index)
    {
        byId_.emplace(entries_[index].id, index);
    }
    frozen_ = true;
}

bool SymbolRegistry::IsFrozen() const noexcept
{
    return frozen_;
}

std::size_t SymbolRegistry::Size() const noexcept
{
    return entries_.size();
}

const std::vector<SymbolRegistry::Entry>&
SymbolRegistry::Entries() const noexcept
{
    return entries_;
}

}
