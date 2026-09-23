#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "source_provenance.hpp"

namespace dillen::parser {

using SourceId = source::SourceId;
inline constexpr SourceId kInvalidSourceId = source::kInvalidSourceId;
using SourceLocation = source::SourceLocation;
using SourceSpan = source::SourceSpan;
using SourceDocumentIdentity = source::SourceDocumentIdentity;

enum class SourceEncoding
{
    Unknown,
    Utf8,
    Utf8Bom,
    Utf16LittleEndian,
    Utf16BigEndian,
    LegacySingleByte,
    Binary
};

class SourceBuffer
{
public:
    SourceBuffer() = default;
    SourceBuffer(
        SourceId id,
        std::string virtualPath,
        std::string physicalPath,
        std::string bytes,
        SourceEncoding encoding = SourceEncoding::Unknown,
        source::SourceDocumentKind kind =
            source::SourceDocumentKind::Authored,
        std::string revision = "working"
    );

    SourceId Id() const noexcept;
    std::string_view VirtualPath() const noexcept;
    std::string_view PhysicalPath() const noexcept;
    std::string_view Bytes() const noexcept;
    SourceEncoding Encoding() const noexcept;
    const SourceDocumentIdentity& Identity() const noexcept;
    std::string_view Slice(const SourceSpan& span) const noexcept;

private:
    SourceId id_ = kInvalidSourceId;
    std::string virtualPath_;
    std::string physicalPath_;
    std::string bytes_;
    SourceEncoding encoding_ = SourceEncoding::Unknown;
    SourceDocumentIdentity identity_;
};

SourceEncoding DetectSourceEncoding(std::string_view bytes) noexcept;

}
