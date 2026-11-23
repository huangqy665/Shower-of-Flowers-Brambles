#include "source_provenance.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <utility>

namespace dillen::source {

namespace {

constexpr std::array<std::uint32_t, 64> kRoundConstants = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
    0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
    0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
    0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
    0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
    0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

std::uint32_t RotateRight(std::uint32_t value, unsigned count) noexcept
{
    return (value >> count) | (value << (32U - count));
}

class Sha256
{
public:
    void Update(std::string_view bytes)
    {
        for (const unsigned char byte : bytes)
        {
            buffer_[bufferSize_++] = byte;
            bitCount_ += 8;
            if (bufferSize_ == buffer_.size())
            {
                Transform(buffer_.data());
                bufferSize_ = 0;
            }
        }
    }

    std::array<std::uint8_t, 32> Finish()
    {
        const std::uint64_t payloadBits = bitCount_;
        buffer_[bufferSize_++] = 0x80U;
        if (bufferSize_ > 56)
        {
            while (bufferSize_ < buffer_.size())
            {
                buffer_[bufferSize_++] = 0;
            }
            Transform(buffer_.data());
            bufferSize_ = 0;
        }
        while (bufferSize_ < 56)
        {
            buffer_[bufferSize_++] = 0;
        }
        for (int shift = 56; shift >= 0; shift -= 8)
        {
            buffer_[bufferSize_++] = static_cast<std::uint8_t>(
                payloadBits >> shift
            );
        }
        Transform(buffer_.data());

        std::array<std::uint8_t, 32> digest{};
        for (std::size_t index = 0; index < state_.size(); ++index)
        {
            digest[index * 4] = static_cast<std::uint8_t>(
                state_[index] >> 24U
            );
            digest[index * 4 + 1] = static_cast<std::uint8_t>(
                state_[index] >> 16U
            );
            digest[index * 4 + 2] = static_cast<std::uint8_t>(
                state_[index] >> 8U
            );
            digest[index * 4 + 3] = static_cast<std::uint8_t>(state_[index]);
        }
        return digest;
    }

private:
    void Transform(const std::uint8_t* block)
    {
        std::array<std::uint32_t, 64> words{};
        for (std::size_t index = 0; index < 16; ++index)
        {
            const std::size_t offset = index * 4;
            words[index] =
                (static_cast<std::uint32_t>(block[offset]) << 24U)
                | (static_cast<std::uint32_t>(block[offset + 1]) << 16U)
                | (static_cast<std::uint32_t>(block[offset + 2]) << 8U)
                | static_cast<std::uint32_t>(block[offset + 3]);
        }
        for (std::size_t index = 16; index < words.size(); ++index)
        {
            const std::uint32_t first =
                RotateRight(words[index - 15], 7)
                ^ RotateRight(words[index - 15], 18)
                ^ (words[index - 15] >> 3U);
            const std::uint32_t second =
                RotateRight(words[index - 2], 17)
                ^ RotateRight(words[index - 2], 19)
                ^ (words[index - 2] >> 10U);
            words[index] = words[index - 16] + first
                + words[index - 7] + second;
        }

        std::uint32_t a = state_[0];
        std::uint32_t b = state_[1];
        std::uint32_t c = state_[2];
        std::uint32_t d = state_[3];
        std::uint32_t e = state_[4];
        std::uint32_t f = state_[5];
        std::uint32_t g = state_[6];
        std::uint32_t h = state_[7];
        for (std::size_t index = 0; index < words.size(); ++index)
        {
            const std::uint32_t sumOne = RotateRight(e, 6)
                ^ RotateRight(e, 11) ^ RotateRight(e, 25);
            const std::uint32_t choice = (e & f) ^ ((~e) & g);
            const std::uint32_t temporaryOne = h + sumOne + choice
                + kRoundConstants[index] + words[index];
            const std::uint32_t sumZero = RotateRight(a, 2)
                ^ RotateRight(a, 13) ^ RotateRight(a, 22);
            const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temporaryTwo = sumZero + majority;
            h = g;
            g = f;
            f = e;
            e = d + temporaryOne;
            d = c;
            c = b;
            b = a;
            a = temporaryOne + temporaryTwo;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<std::uint32_t, 8> state_ = {
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U
    };
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t bufferSize_ = 0;
    std::uint64_t bitCount_ = 0;
};

bool ValidCanonicalPath(std::string_view path) noexcept
{
    if (path.empty() || path.front() == '/' || path.find('\\') != path.npos)
    {
        return false;
    }
    std::size_t begin = 0;
    while (begin <= path.size())
    {
        const std::size_t end = path.find('/', begin);
        const std::string_view part = path.substr(
            begin,
            end == path.npos ? path.size() - begin : end - begin
        );
        if (part.empty() || part == "." || part == "..")
        {
            return false;
        }
        if (end == path.npos)
        {
            break;
        }
        begin = end + 1;
    }
    return true;
}

bool ValidName(std::string_view value) noexcept
{
    return !value.empty()
        && std::all_of(
            value.begin(),
            value.end(),
            [](unsigned char character)
            {
                return std::isalnum(character) != 0
                    || character == '.'
                    || character == '_'
                    || character == '-';
            }
        );
}

bool SpanLess(const SourceSpan& first, const SourceSpan& second) noexcept
{
    if (first.begin.source != second.begin.source)
    {
        return first.begin.source < second.begin.source;
    }
    if (first.begin.offset != second.begin.offset)
    {
        return first.begin.offset < second.begin.offset;
    }
    return first.end.offset < second.end.offset;
}

}

bool SourceSpan::IsKnown() const noexcept
{
    return begin.line != 0 && end.line != 0;
}

bool SourceSpan::IsValid() const noexcept
{
    return begin.source != kInvalidSourceId
        && begin.source == end.source
        && begin.offset <= end.offset;
}

std::size_t SourceSpan::Length() const noexcept
{
    return IsValid() ? end.offset - begin.offset : 0;
}

bool SourceSpan::Intersects(const SourceSpan& other) const noexcept
{
    return IsValid()
        && other.IsValid()
        && begin.source == other.begin.source
        && begin.offset < other.end.offset
        && other.begin.offset < end.offset;
}

bool operator==(
    const SourceDocumentIdentity& first,
    const SourceDocumentIdentity& second
) noexcept
{
    return first.id == second.id
        && first.kind == second.kind
        && first.canonicalPath == second.canonicalPath
        && first.revision == second.revision
        && first.contentDigest == second.contentDigest
        && first.byteSize == second.byteSize;
}

bool operator!=(
    const SourceDocumentIdentity& first,
    const SourceDocumentIdentity& second
) noexcept
{
    return !(first == second);
}

bool SameStableSource(
    const SourceDocumentIdentity& first,
    const SourceDocumentIdentity& second
) noexcept
{
    return first.kind == second.kind
        && first.canonicalPath == second.canonicalPath
        && first.revision == second.revision
        && first.contentDigest == second.contentDigest
        && first.byteSize == second.byteSize;
}

bool IsValidSourceDocumentIdentity(
    const SourceDocumentIdentity& identity
) noexcept
{
    return identity.id != kInvalidSourceId
        && identity.kind != SourceDocumentKind::Unknown
        && ValidCanonicalPath(identity.canonicalPath)
        && !identity.revision.empty()
        && IsValidSourceContentDigest(identity.contentDigest);
}

bool IsValidSourceTransformIdentity(
    const SourceTransformIdentity& identity
) noexcept
{
    return ValidName(identity.canonicalName)
        && identity.version > 0
        && IsValidSourceContentDigest(identity.implementationDigest);
}

bool SourceMap::DocumentKeyLess::operator()(
    std::pair<std::string_view, std::string_view> first,
    std::pair<std::string_view, std::string_view> second
) const noexcept
{
    return first < second;
}

SourceDocumentRegisterResult SourceMap::RegisterDocument(
    SourceDocumentIdentity identity
)
{
    if (!IsValidSourceDocumentIdentity(identity))
    {
        return SourceDocumentRegisterResult::Invalid;
    }
    auto position = documents_.end();
    if (!documents_.empty() && identity.id <= documents_.back().id)
    {
        position = std::lower_bound(
            documents_.begin(),
            documents_.end(),
            identity.id,
            [](const SourceDocumentIdentity& document, SourceId value)
            {
                return document.id < value;
            }
        );
        if (position != documents_.end() && position->id == identity.id)
        {
            return *position == identity
                ? SourceDocumentRegisterResult::Duplicate
                : SourceDocumentRegisterResult::Conflict;
        }
    }

    const auto registered = documentIdsByStableName_.emplace(
        std::make_pair(identity.canonicalPath, identity.revision),
        identity.id
    );
    if (!registered.second)
    {
        return SourceDocumentRegisterResult::Conflict;
    }
    try
    {
        if (position == documents_.end())
        {
            documents_.push_back(std::move(identity));
        }
        else
        {
            documents_.insert(position, std::move(identity));
        }
    }
    catch (...)
    {
        documentIdsByStableName_.erase(registered.first);
        throw;
    }
    return SourceDocumentRegisterResult::Added;
}

SourceDocumentRegisterResult SourceMap::ReplaceDocument(
    SourceDocumentIdentity identity
)
{
    if (!IsValidSourceDocumentIdentity(identity))
    {
        return SourceDocumentRegisterResult::Invalid;
    }
    const auto existing = std::lower_bound(
        documents_.begin(),
        documents_.end(),
        identity.id,
        [](const SourceDocumentIdentity& document, SourceId value)
        {
            return document.id < value;
        }
    );
    if (existing == documents_.end() || existing->id != identity.id)
    {
        return SourceDocumentRegisterResult::Conflict;
    }
    if (existing->kind != identity.kind
        || existing->canonicalPath != identity.canonicalPath
        || existing->revision != identity.revision)
    {
        return SourceDocumentRegisterResult::Conflict;
    }
    if (*existing == identity)
    {
        return SourceDocumentRegisterResult::Duplicate;
    }
    *existing = std::move(identity);
    return SourceDocumentRegisterResult::Replaced;
}

bool SourceMap::ReplaceTransformForOutputDocument(
    SourceId output,
    const SourceTransformIdentity& transform
)
{
    if (FindDocument(output) == nullptr
        || !IsValidSourceTransformIdentity(transform))
    {
        return false;
    }
    bool replaced = false;
    for (SourceMapEntry& entry : entries_)
    {
        if (entry.output.begin.source == output)
        {
            entry.transform = transform;
            replaced = true;
        }
    }
    return replaced;
}

SourceMapAddResult SourceMap::Add(SourceMapEntry entry)
{
    if (!entry.output.IsValid()
        || entry.output.Length() == 0
        || entry.origins.empty()
        || !IsValidSourceTransformIdentity(entry.transform))
    {
        return SourceMapAddResult::Invalid;
    }
    if (!SpanBelongsToKnownDocument(entry.output))
    {
        return SourceMapAddResult::UnknownDocument;
    }
    for (const SourceMapOrigin& origin : entry.origins)
    {
        if (origin.role.empty()
            || !origin.span.IsValid()
            || origin.span.Length() == 0)
        {
            return SourceMapAddResult::Invalid;
        }
        if (!SpanBelongsToKnownDocument(origin.span))
        {
            return SourceMapAddResult::UnknownDocument;
        }
    }
    if (std::any_of(
            entries_.begin(),
            entries_.end(),
            [&entry](const SourceMapEntry& existing)
            {
                return existing.output.Intersects(entry.output);
            }))
    {
        return SourceMapAddResult::OverlappingOutput;
    }

    std::sort(
        entry.origins.begin(),
        entry.origins.end(),
        [](const SourceMapOrigin& first, const SourceMapOrigin& second)
        {
            if (SpanLess(first.span, second.span))
            {
                return true;
            }
            if (SpanLess(second.span, first.span))
            {
                return false;
            }
            return first.role < second.role;
        }
    );
    const SourceSpan insertedOutput = entry.output;
    entries_.push_back(std::move(entry));
    std::sort(
        entries_.begin(),
        entries_.end(),
        [](const SourceMapEntry& first, const SourceMapEntry& second)
        {
            return SpanLess(first.output, second.output);
        }
    );
    if (HasDocumentCycle())
    {
        const auto inserted = std::find_if(
            entries_.begin(),
            entries_.end(),
            [&insertedOutput](const SourceMapEntry& candidate)
            {
                return candidate.output.begin.source
                    == insertedOutput.begin.source
                    && candidate.output.begin.offset
                        == insertedOutput.begin.offset
                    && candidate.output.end.offset
                        == insertedOutput.end.offset;
            }
        );
        if (inserted != entries_.end())
        {
            entries_.erase(inserted);
        }
        return SourceMapAddResult::Cycle;
    }
    return SourceMapAddResult::Added;
}

bool SourceMap::Validate(std::string& message) const
{
    message.clear();
    std::set<SourceId> ids;
    std::set<std::pair<std::string, std::string>> stableNames;
    for (const SourceDocumentIdentity& document : documents_)
    {
        if (!IsValidSourceDocumentIdentity(document)
            || !ids.insert(document.id).second
            || !stableNames.emplace(
                document.canonicalPath,
                document.revision).second)
        {
            message = "Source Map contains an invalid or duplicate document";
            return false;
        }
    }
    for (std::size_t index = 0; index < entries_.size(); ++index)
    {
        const SourceMapEntry& entry = entries_[index];
        if (!entry.output.IsValid()
            || entry.output.Length() == 0
            || !SpanBelongsToKnownDocument(entry.output)
            || entry.origins.empty()
            || !IsValidSourceTransformIdentity(entry.transform))
        {
            message = "Source Map contains an invalid mapping";
            return false;
        }
        for (const SourceMapOrigin& origin : entry.origins)
        {
            if (origin.role.empty()
                || origin.span.Length() == 0
                || !SpanBelongsToKnownDocument(origin.span))
            {
                message = "Source Map contains an invalid origin";
                return false;
            }
        }
        if (index > 0
            && entries_[index - 1].output.Intersects(entry.output))
        {
            message = "Source Map output ranges overlap";
            return false;
        }
    }
    if (HasDocumentCycle())
    {
        message = "Source Map contains a provenance cycle";
        return false;
    }
    return true;
}

SourceMapMergeResult SourceMap::MergeFrom(
    const SourceMap& source,
    std::vector<std::pair<SourceId, SourceId>>& remappedIds,
    std::string& message
)
{
    remappedIds.clear();
    message.clear();
    std::string validationMessage;
    if (!Validate(validationMessage) || !source.Validate(validationMessage))
    {
        message = validationMessage.empty()
            ? "Source Map merge received an invalid map"
            : std::move(validationMessage);
        return SourceMapMergeResult::InvalidSource;
    }

    SourceMap candidate = *this;
    const auto translated = [&remappedIds](SourceId id) -> SourceId
    {
        const auto found = std::lower_bound(
            remappedIds.begin(),
            remappedIds.end(),
            id,
            [](const auto& entry, SourceId value)
            {
                return entry.first < value;
            }
        );
        return found != remappedIds.end() && found->first == id
            ? found->second
            : kInvalidSourceId;
    };
    std::uint64_t nextAvailableId = 1;
    const auto allocate = [&candidate, &nextAvailableId]() -> SourceId
    {
        while (nextAvailableId <= std::numeric_limits<SourceId>::max())
        {
            const SourceId id = static_cast<SourceId>(nextAvailableId++);
            if (candidate.FindDocument(id) == nullptr)
            {
                return id;
            }
        }
        return kInvalidSourceId;
    };

    for (const SourceDocumentIdentity& sourceDocument : source.Documents())
    {
        const auto stableName = candidate.documentIdsByStableName_.find(
            std::make_pair(
                std::string_view(sourceDocument.canonicalPath),
                std::string_view(sourceDocument.revision))
        );
        const SourceDocumentIdentity* same =
            stableName != candidate.documentIdsByStableName_.end()
                ? candidate.FindDocument(stableName->second)
                : nullptr;
        if (same != nullptr && SameStableSource(*same, sourceDocument))
        {
            remappedIds.emplace_back(sourceDocument.id, same->id);
            continue;
        }

        SourceDocumentIdentity imported = sourceDocument;
        if (candidate.FindDocument(imported.id) != nullptr)
        {
            imported.id = allocate();
        }
        if (imported.id == kInvalidSourceId)
        {
            message = "Source Map merge exhausted the SourceId namespace";
            return SourceMapMergeResult::IdSpaceExhausted;
        }
        const SourceDocumentRegisterResult registered =
            candidate.RegisterDocument(imported);
        if (registered != SourceDocumentRegisterResult::Added)
        {
            message = "Source Map merge found incompatible identities for '"
                + sourceDocument.canonicalPath + "'";
            return SourceMapMergeResult::IdentityConflict;
        }
        remappedIds.emplace_back(sourceDocument.id, imported.id);
    }

    for (const SourceMapEntry& sourceEntry : source.Entries())
    {
        SourceMapEntry imported = sourceEntry;
        imported.output.begin.source = translated(
            sourceEntry.output.begin.source);
        imported.output.end.source = imported.output.begin.source;
        for (std::size_t index = 0; index < imported.origins.size(); ++index)
        {
            imported.origins[index].span.begin.source = translated(
                sourceEntry.origins[index].span.begin.source);
            imported.origins[index].span.end.source =
                imported.origins[index].span.begin.source;
        }
        if (imported.output.begin.source == kInvalidSourceId
            || std::any_of(
                imported.origins.begin(),
                imported.origins.end(),
                [](const SourceMapOrigin& origin)
                {
                    return origin.span.begin.source == kInvalidSourceId;
                })
            || candidate.Add(std::move(imported))
                != SourceMapAddResult::Added)
        {
            message = "Source Map merge could not import a provenance entry";
            return SourceMapMergeResult::MappingConflict;
        }
    }

    *this = std::move(candidate);
    return SourceMapMergeResult::Merged;
}

bool SourceMap::BuildOriginClosure(
    const std::vector<SourceId>& outputs,
    SourceMap& closure,
    std::string& message
) const
{
    closure = {};
    if (!Validate(message))
    {
        return false;
    }
    std::set<SourceId> selected;
    for (SourceId output : outputs)
    {
        if (FindDocument(output) == nullptr)
        {
            message = "Source Map closure names an unknown output document";
            return false;
        }
        selected.insert(output);
    }
    bool changed = true;
    while (changed)
    {
        changed = false;
        for (const SourceMapEntry& entry : entries_)
        {
            if (selected.count(entry.output.begin.source) == 0)
            {
                continue;
            }
            for (const SourceMapOrigin& origin : entry.origins)
            {
                changed = selected.insert(origin.span.begin.source).second
                    || changed;
            }
        }
    }

    SourceMap candidate;
    for (const SourceDocumentIdentity& document : documents_)
    {
        if (selected.count(document.id) != 0
            && candidate.RegisterDocument(document)
                != SourceDocumentRegisterResult::Added)
        {
            message = "Source Map closure could not register a document";
            return false;
        }
    }
    for (const SourceMapEntry& entry : entries_)
    {
        if (selected.count(entry.output.begin.source) != 0
            && candidate.Add(entry) != SourceMapAddResult::Added)
        {
            message = "Source Map closure could not register a mapping";
            return false;
        }
    }
    closure = std::move(candidate);
    message.clear();
    return true;
}

bool SourceMap::CoversDocument(SourceId id) const noexcept
{
    const SourceDocumentIdentity* document = FindDocument(id);
    if (document == nullptr)
    {
        return false;
    }
    std::uint64_t covered = 0;
    for (const SourceMapEntry& entry : entries_)
    {
        if (entry.output.begin.source != id)
        {
            continue;
        }
        if (entry.output.begin.offset != covered)
        {
            return false;
        }
        covered = entry.output.end.offset;
    }
    return covered == document->byteSize;
}

const SourceDocumentIdentity* SourceMap::FindDocument(
    SourceId id
) const noexcept
{
    const auto found = std::lower_bound(
        documents_.begin(),
        documents_.end(),
        id,
        [](const SourceDocumentIdentity& document, SourceId value)
        {
            return document.id < value;
        }
    );
    return found != documents_.end() && found->id == id
        ? &*found
        : nullptr;
}

const std::vector<SourceDocumentIdentity>& SourceMap::Documents() const noexcept
{
    return documents_;
}

const std::vector<SourceMapEntry>& SourceMap::Entries() const noexcept
{
    return entries_;
}

std::vector<SourceTrace> SourceMap::TraceToRoots(
    const SourceSpan& span
) const
{
    std::vector<SourceTrace> traces;
    if (!SpanBelongsToKnownDocument(span))
    {
        return traces;
    }

    const auto trace = [this](
        const auto& self,
        const SourceSpan& current,
        SourceTrace path,
        std::set<SourceId> active,
        std::vector<SourceTrace>& output
    ) -> void
    {
        if (!active.insert(current.begin.source).second)
        {
            return;
        }
        std::vector<const SourceMapEntry*> mappings;
        for (const SourceMapEntry& entry : entries_)
        {
            if (entry.output.Intersects(current))
            {
                mappings.push_back(&entry);
            }
        }
        if (mappings.empty())
        {
            path.push_back({current, {}, 0});
            output.push_back(std::move(path));
            return;
        }
        for (const SourceMapEntry* mapping : mappings)
        {
            SourceTrace next = path;
            next.push_back({
                current,
                mapping->transform.canonicalName,
                mapping->transform.version
            });
            for (const SourceMapOrigin& origin : mapping->origins)
            {
                self(self, origin.span, next, active, output);
            }
        }
    };
    trace(trace, span, {}, {}, traces);
    return traces;
}

bool SourceMap::SpanBelongsToKnownDocument(
    const SourceSpan& span
) const noexcept
{
    if (!span.IsValid())
    {
        return false;
    }
    const SourceDocumentIdentity* document = FindDocument(span.begin.source);
    return document != nullptr && span.end.offset <= document->byteSize;
}

bool SourceMap::HasDocumentCycle() const
{
    std::map<SourceId, std::set<SourceId>> edges;
    for (const SourceMapEntry& entry : entries_)
    {
        for (const SourceMapOrigin& origin : entry.origins)
        {
            edges[entry.output.begin.source].insert(origin.span.begin.source);
        }
    }
    std::set<SourceId> active;
    std::set<SourceId> complete;
    const auto visit = [&edges, &active, &complete](
        const auto& self,
        SourceId current
    ) -> bool
    {
        if (active.count(current) != 0)
        {
            return true;
        }
        if (complete.count(current) != 0)
        {
            return false;
        }
        active.insert(current);
        const auto found = edges.find(current);
        if (found != edges.end())
        {
            for (SourceId next : found->second)
            {
                if (self(self, next))
                {
                    return true;
                }
            }
        }
        active.erase(current);
        complete.insert(current);
        return false;
    };
    for (const auto& edge : edges)
    {
        if (visit(visit, edge.first))
        {
            return true;
        }
    }
    return false;
}

bool IsValidSourceContentDigest(std::string_view digest) noexcept
{
    return digest.size() == 64
        && std::all_of(
            digest.begin(),
            digest.end(),
            [](unsigned char character)
            {
                return (character >= '0' && character <= '9')
                    || (character >= 'a' && character <= 'f');
            }
        );
}

std::string ComputeSourceContentDigest(std::string_view bytes)
{
    Sha256 hash;
    hash.Update(bytes);
    const std::array<std::uint8_t, 32> digest = hash.Finish();
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (const std::uint8_t byte : digest)
    {
        output << std::setw(2) << static_cast<unsigned>(byte);
    }
    return output.str();
}

bool ComputeSourceMapDigest(
    const SourceMap& sourceMap,
    std::string& digest,
    std::string& message
)
{
    digest.clear();
    if (!sourceMap.Validate(message))
    {
        return false;
    }

    const auto appendText = [](std::string& output, std::string_view value)
    {
        output += std::to_string(value.size());
        output.push_back(':');
        output.append(value);
        output.push_back(';');
    };
    const auto appendNumber = [](std::string& output, std::uint64_t value)
    {
        output += std::to_string(value);
        output.push_back(';');
    };
    const auto documentLess = [](
        const SourceDocumentIdentity* first,
        const SourceDocumentIdentity* second)
    {
        if (first->kind != second->kind) return first->kind < second->kind;
        if (first->canonicalPath != second->canonicalPath)
        {
            return first->canonicalPath < second->canonicalPath;
        }
        if (first->revision != second->revision)
        {
            return first->revision < second->revision;
        }
        if (first->contentDigest != second->contentDigest)
        {
            return first->contentDigest < second->contentDigest;
        }
        return first->byteSize < second->byteSize;
    };
    const auto appendDocument = [&appendText, &appendNumber](
        std::string& output,
        const SourceDocumentIdentity& document)
    {
        appendNumber(output, static_cast<std::uint64_t>(document.kind));
        appendText(output, document.canonicalPath);
        appendText(output, document.revision);
        appendText(output, document.contentDigest);
        appendNumber(output, document.byteSize);
    };

    std::vector<const SourceDocumentIdentity*> documents;
    documents.reserve(sourceMap.Documents().size());
    for (const SourceDocumentIdentity& document : sourceMap.Documents())
    {
        documents.push_back(&document);
    }
    std::sort(documents.begin(), documents.end(), documentLess);

    std::string canonical = "dillen.source-map.v1;";
    appendNumber(canonical, documents.size());
    for (const SourceDocumentIdentity* document : documents)
    {
        appendDocument(canonical, *document);
    }

    const auto entryLess = [&sourceMap, &documentLess](
        const SourceMapEntry* first,
        const SourceMapEntry* second)
    {
        const SourceDocumentIdentity* firstDocument =
            sourceMap.FindDocument(first->output.begin.source);
        const SourceDocumentIdentity* secondDocument =
            sourceMap.FindDocument(second->output.begin.source);
        if (documentLess(firstDocument, secondDocument)) return true;
        if (documentLess(secondDocument, firstDocument)) return false;
        if (first->output.begin.offset != second->output.begin.offset)
        {
            return first->output.begin.offset < second->output.begin.offset;
        }
        return first->output.end.offset < second->output.end.offset;
    };
    std::vector<const SourceMapEntry*> entries;
    entries.reserve(sourceMap.Entries().size());
    for (const SourceMapEntry& entry : sourceMap.Entries())
    {
        entries.push_back(&entry);
    }
    std::sort(entries.begin(), entries.end(), entryLess);
    appendNumber(canonical, entries.size());
    for (const SourceMapEntry* entry : entries)
    {
        appendDocument(
            canonical,
            *sourceMap.FindDocument(entry->output.begin.source));
        appendNumber(canonical, entry->output.begin.offset);
        appendNumber(canonical, entry->output.end.offset);
        appendText(canonical, entry->transform.canonicalName);
        appendNumber(canonical, entry->transform.version);
        appendText(canonical, entry->transform.implementationDigest);

        std::vector<const SourceMapOrigin*> origins;
        origins.reserve(entry->origins.size());
        for (const SourceMapOrigin& origin : entry->origins)
        {
            origins.push_back(&origin);
        }
        std::sort(
            origins.begin(),
            origins.end(),
            [&sourceMap, &documentLess](
                const SourceMapOrigin* first,
                const SourceMapOrigin* second)
            {
                const SourceDocumentIdentity* firstDocument =
                    sourceMap.FindDocument(first->span.begin.source);
                const SourceDocumentIdentity* secondDocument =
                    sourceMap.FindDocument(second->span.begin.source);
                if (documentLess(firstDocument, secondDocument)) return true;
                if (documentLess(secondDocument, firstDocument)) return false;
                if (first->span.begin.offset != second->span.begin.offset)
                {
                    return first->span.begin.offset
                        < second->span.begin.offset;
                }
                if (first->span.end.offset != second->span.end.offset)
                {
                    return first->span.end.offset < second->span.end.offset;
                }
                return first->role < second->role;
            });
        appendNumber(canonical, origins.size());
        for (const SourceMapOrigin* origin : origins)
        {
            appendDocument(
                canonical,
                *sourceMap.FindDocument(origin->span.begin.source));
            appendNumber(canonical, origin->span.begin.offset);
            appendNumber(canonical, origin->span.end.offset);
            appendText(canonical, origin->role);
        }
    }

    digest = ComputeSourceContentDigest(canonical);
    message.clear();
    return true;
}

}
