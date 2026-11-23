#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dillen::source {

using SourceId = std::uint32_t;

inline constexpr SourceId kInvalidSourceId = 0;

enum class SourceDocumentKind
{
    Unknown,
    Authored,
    External,
    Normalized,
    Generated,
    Semantic,
    Frozen
};

struct SourceLocation
{
    SourceId source = kInvalidSourceId;
    std::size_t offset = 0;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
};

struct SourceSpan
{
    SourceLocation begin;
    SourceLocation end;

    bool IsKnown() const noexcept;
    bool IsValid() const noexcept;
    std::size_t Length() const noexcept;
    bool Intersects(const SourceSpan& other) const noexcept;
};

struct SourceDocumentIdentity
{
    SourceId id = kInvalidSourceId;
    SourceDocumentKind kind = SourceDocumentKind::Unknown;
    std::string canonicalPath;
    std::string revision;
    std::string contentDigest;
    std::uint64_t byteSize = 0;
};

bool operator==(
    const SourceDocumentIdentity& first,
    const SourceDocumentIdentity& second
) noexcept;
bool operator!=(
    const SourceDocumentIdentity& first,
    const SourceDocumentIdentity& second
) noexcept;
bool SameStableSource(
    const SourceDocumentIdentity& first,
    const SourceDocumentIdentity& second
) noexcept;
bool IsValidSourceDocumentIdentity(
    const SourceDocumentIdentity& identity
) noexcept;

struct SourceTransformIdentity
{
    std::string canonicalName;
    std::uint32_t version = 0;
    std::string implementationDigest;
};

bool IsValidSourceTransformIdentity(
    const SourceTransformIdentity& identity
) noexcept;

struct SourceMapOrigin
{
    SourceSpan span;
    std::string role;
};

struct SourceMapEntry
{
    SourceSpan output;
    std::vector<SourceMapOrigin> origins;
    SourceTransformIdentity transform;
};

enum class SourceDocumentRegisterResult
{
    Added,
    Replaced,
    Duplicate,
    Conflict,
    Invalid
};

enum class SourceMapAddResult
{
    Added,
    Invalid,
    UnknownDocument,
    OverlappingOutput,
    Cycle
};

enum class SourceMapMergeResult
{
    Merged,
    InvalidSource,
    IdentityConflict,
    IdSpaceExhausted,
    MappingConflict
};

struct SourceTraceFrame
{
    SourceSpan span;
    std::string transform;
    std::uint32_t transformVersion = 0;
};

using SourceTrace = std::vector<SourceTraceFrame>;

class SourceMap
{
public:
    SourceDocumentRegisterResult RegisterDocument(
        SourceDocumentIdentity identity
    );
    SourceDocumentRegisterResult ReplaceDocument(
        SourceDocumentIdentity identity
    );
    bool ReplaceTransformForOutputDocument(
        SourceId output,
        const SourceTransformIdentity& transform
    );
    SourceMapAddResult Add(SourceMapEntry entry);

    bool Validate(std::string& message) const;
    SourceMapMergeResult MergeFrom(
        const SourceMap& source,
        std::vector<std::pair<SourceId, SourceId>>& remappedIds,
        std::string& message
    );
    bool BuildOriginClosure(
        const std::vector<SourceId>& outputs,
        SourceMap& closure,
        std::string& message
    ) const;
    bool CoversDocument(SourceId id) const noexcept;
    const SourceDocumentIdentity* FindDocument(SourceId id) const noexcept;
    const std::vector<SourceDocumentIdentity>& Documents() const noexcept;
    const std::vector<SourceMapEntry>& Entries() const noexcept;
    std::vector<SourceTrace> TraceToRoots(const SourceSpan& span) const;

private:
    struct DocumentKeyLess
    {
        using is_transparent = void;

        bool operator()(
            std::pair<std::string_view, std::string_view> first,
            std::pair<std::string_view, std::string_view> second
        ) const noexcept;
    };

    bool SpanBelongsToKnownDocument(const SourceSpan& span) const noexcept;
    bool HasDocumentCycle() const;

    std::vector<SourceDocumentIdentity> documents_;
    std::vector<SourceMapEntry> entries_;
    std::map<
        std::pair<std::string, std::string>,
        SourceId,
        DocumentKeyLess
    > documentIdsByStableName_;
};

bool IsValidSourceContentDigest(std::string_view digest) noexcept;
std::string ComputeSourceContentDigest(std::string_view bytes);
bool ComputeSourceMapDigest(
    const SourceMap& sourceMap,
    std::string& digest,
    std::string& message
);

}
