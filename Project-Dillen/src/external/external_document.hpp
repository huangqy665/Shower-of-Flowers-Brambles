#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

#include "source_diagnostic.hpp"
#include "source_provenance.hpp"

namespace dillen::external {

struct ExternalDocument
{
    source::SourceDocumentIdentity identity;
    std::string mediaType;
    std::string bytes;
};

struct ExternalCorpusIdentity
{
    std::string canonicalName;
    std::string revision;
    std::string contentDigest;
};

bool operator==(
    const ExternalCorpusIdentity& first,
    const ExternalCorpusIdentity& second
) noexcept;
bool operator!=(
    const ExternalCorpusIdentity& first,
    const ExternalCorpusIdentity& second
) noexcept;
std::string ComputeExternalCorpusDigest(
    const std::vector<ExternalDocument>& documents
);
bool ValidateExternalCorpusIdentity(
    const ExternalCorpusIdentity& identity,
    const std::vector<ExternalDocument>& documents
) noexcept;

bool ValidateExternalDocument(
    const ExternalDocument& document,
    std::string& message
);

struct ExternalImporterIdentity
{
    std::string canonicalName;
    std::uint32_t version = 0;
    std::string implementationDigest;
};

bool operator==(
    const ExternalImporterIdentity& first,
    const ExternalImporterIdentity& second
) noexcept;
bool operator!=(
    const ExternalImporterIdentity& first,
    const ExternalImporterIdentity& second
) noexcept;
bool IsValidExternalImporterIdentity(
    const ExternalImporterIdentity& identity
) noexcept;

struct NormalizedSchemaIdentity
{
    std::string canonicalName;
    std::uint32_t version = 0;
    std::string contentDigest;
};

bool operator==(
    const NormalizedSchemaIdentity& first,
    const NormalizedSchemaIdentity& second
) noexcept;
bool IsValidNormalizedSchemaIdentity(
    const NormalizedSchemaIdentity& identity
) noexcept;

using NormalizedNodeId = std::uint32_t;
inline constexpr NormalizedNodeId kInvalidNormalizedNode =
    std::numeric_limits<NormalizedNodeId>::max();

enum class NormalizedNodeKind
{
    Null,
    Boolean,
    Integer,
    Decimal,
    String,
    Symbol,
    Date,
    List,
    Object
};

enum class NormalizedRelation
{
    Assign,
    Equal,
    NotEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual
};

struct NormalizedMember
{
    std::string key;
    source::SourceSpan keySpan;
    NormalizedRelation relation = NormalizedRelation::Assign;
    NormalizedNodeId value = kInvalidNormalizedNode;
    source::SourceSpan span;
};

struct NormalizedNode
{
    NormalizedNodeKind kind = NormalizedNodeKind::Null;
    source::SourceSpan span;
    std::string scalar;
    std::vector<NormalizedNodeId> items;
    std::vector<NormalizedMember> members;
};

struct NormalizedExternalDocument
{
    source::SourceDocumentIdentity identity;
    ExternalCorpusIdentity corpus;
    ExternalImporterIdentity importer;
    NormalizedSchemaIdentity schema;
    std::string canonicalBytes;
    std::vector<NormalizedNode> nodes;
    NormalizedNodeId root = kInvalidNormalizedNode;
    source::SourceMap sourceMap;
};

// What a Mapping Profile actually read.
//
// The Normalized form keeps everything the corpus said -- order, duplicates,
// unknown keys, structure. That makes "nothing is lost on import" true by
// construction, because an importer that interprets nothing cannot drop
// anything. The Mapping stage is where loss becomes possible: a profile reads
// the three members it understands out of forty and the other thirty-seven
// simply never come up.
//
// Nothing here can stop a profile from ignoring a member -- much of the time
// ignoring one is correct. What it can do is make the ignoring COUNTABLE, so
// "the mapping handles this document" is a claim with a number behind it
// rather than an absence of complaints. A silent drop and a deliberate
// omission look identical from the outside until someone writes the number
// down.
//
// Marking is by (node, member) rather than by node, because a Clausewitz
// object routinely repeats a key and the two occurrences are different facts.
class NormalizedConsumption
{
public:
    // Sizes the table to a document. A consumption built for one document and
    // used with another marks nothing, rather than marking the wrong things.
    void Reset(const NormalizedExternalDocument& document);

    void MarkMember(NormalizedNodeId node, std::size_t member);
    // Marks a member and everything beneath its value. For a profile that
    // consumes a whole subtree wholesale -- a nested block copied across --
    // this is the honest mark, and it is a different statement from marking
    // only the member that names it.
    void MarkSubtree(
        const NormalizedExternalDocument& document,
        NormalizedNodeId node
    );

    bool IsMemberConsumed(
        NormalizedNodeId node,
        std::size_t member
    ) const noexcept;
    std::size_t MemberCount() const noexcept;
    std::size_t ConsumedCount() const noexcept;

private:
    std::vector<std::vector<bool>> members_;
    std::size_t total_ = 0;
};

struct NormalizedUnconsumedMember
{
    NormalizedNodeId node = kInvalidNormalizedNode;
    std::size_t member = 0;
    std::string key;
    source::SourceSpan span;
};

// Every member the mapping did not mark, in document order, with the span
// that points at the original text.
std::vector<NormalizedUnconsumedMember> CollectUnconsumedMembers(
    const NormalizedExternalDocument& document,
    const NormalizedConsumption& consumption
);

bool SealNormalizedExternalDocument(
    NormalizedExternalDocument& document,
    std::string& message
);
bool ValidateNormalizedExternalDocument(
    const NormalizedExternalDocument& document,
    std::string& message
);

using ExternalImportFunction = std::function<bool(
    const std::vector<ExternalDocument>&,
    NormalizedExternalDocument&,
    source::SourceDiagnosticBag&
)>;

struct ExternalImporterDefinition
{
    ExternalImporterIdentity identity;
    std::vector<std::string> acceptedMediaTypes;
    NormalizedSchemaIdentity outputSchema;
    ExternalImportFunction import;
};

enum class ExternalImporterRegisterResult
{
    Added,
    Duplicate,
    Invalid,
    Frozen
};

enum class ExternalImportStatus
{
    Imported,
    RegistryNotFrozen,
    ImporterNotFound,
    InvalidInput,
    ImportRejected,
    InvalidOutput
};

struct ExternalImportReport
{
    ExternalImportStatus status = ExternalImportStatus::InvalidInput;
    std::string message;

    explicit operator bool() const noexcept
    {
        return status == ExternalImportStatus::Imported;
    }
};

class ExternalImporterRegistry
{
public:
    ExternalImporterRegisterResult Register(
        ExternalImporterDefinition definition
    );
    void Freeze();
    bool IsFrozen() const noexcept;
    const ExternalImporterDefinition* Find(
        const std::string& canonicalName,
        std::uint32_t version
    ) const noexcept;
    ExternalImportReport Import(
        const std::string& canonicalName,
        std::uint32_t version,
        ExternalCorpusIdentity corpus,
        std::vector<ExternalDocument> documents,
        NormalizedExternalDocument& output,
        source::SourceDiagnosticBag& diagnostics
    ) const;

private:
    std::vector<ExternalImporterDefinition> definitions_;
    bool frozen_ = false;
};

}
