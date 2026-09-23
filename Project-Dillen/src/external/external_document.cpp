#include "external_document.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include <utility>

namespace dillen::external {

namespace {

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

bool IsContainer(NormalizedNodeKind kind) noexcept
{
    return kind == NormalizedNodeKind::List
        || kind == NormalizedNodeKind::Object;
}

}

bool ValidateExternalDocument(
    const ExternalDocument& document,
    std::string& message
)
{
    message.clear();
    if (!source::IsValidSourceDocumentIdentity(document.identity)
        || document.identity.kind != source::SourceDocumentKind::External
        || document.mediaType.empty()
        || document.identity.byteSize != document.bytes.size()
        || document.identity.contentDigest
            != source::ComputeSourceContentDigest(document.bytes))
    {
        message = "External Document identity does not match its bytes";
        return false;
    }
    return true;
}

bool operator==(
    const ExternalCorpusIdentity& first,
    const ExternalCorpusIdentity& second
) noexcept
{
    return first.canonicalName == second.canonicalName
        && first.revision == second.revision
        && first.contentDigest == second.contentDigest;
}

bool operator!=(
    const ExternalCorpusIdentity& first,
    const ExternalCorpusIdentity& second
) noexcept
{
    return !(first == second);
}

std::string ComputeExternalCorpusDigest(
    const std::vector<ExternalDocument>& documents
)
{
    std::vector<const ExternalDocument*> ordered;
    ordered.reserve(documents.size());
    for (const ExternalDocument& document : documents)
    {
        ordered.push_back(&document);
    }
    std::sort(
        ordered.begin(),
        ordered.end(),
        [](const ExternalDocument* first, const ExternalDocument* second)
        {
            if (first->identity.canonicalPath
                != second->identity.canonicalPath)
            {
                return first->identity.canonicalPath
                    < second->identity.canonicalPath;
            }
            return first->identity.revision < second->identity.revision;
        }
    );
    std::ostringstream payload;
    payload << "dillen.external.corpus.v1;" << ordered.size() << ';';
    for (const ExternalDocument* document : ordered)
    {
        payload << document->identity.canonicalPath.size() << ':'
            << document->identity.canonicalPath << ';'
            << document->identity.revision.size() << ':'
            << document->identity.revision << ';'
            << document->mediaType.size() << ':'
            << document->mediaType << ';'
            << document->bytes.size() << ':'
            << document->bytes << ';';
    }
    return source::ComputeSourceContentDigest(payload.str());
}

bool ValidateExternalCorpusIdentity(
    const ExternalCorpusIdentity& identity,
    const std::vector<ExternalDocument>& documents
) noexcept
{
    return ValidName(identity.canonicalName)
        && !identity.revision.empty()
        && source::IsValidSourceContentDigest(identity.contentDigest)
        && identity.contentDigest == ComputeExternalCorpusDigest(documents);
}

bool operator==(
    const ExternalImporterIdentity& first,
    const ExternalImporterIdentity& second
) noexcept
{
    return first.canonicalName == second.canonicalName
        && first.version == second.version
        && first.implementationDigest == second.implementationDigest;
}

bool operator!=(
    const ExternalImporterIdentity& first,
    const ExternalImporterIdentity& second
) noexcept
{
    return !(first == second);
}

bool IsValidExternalImporterIdentity(
    const ExternalImporterIdentity& identity
) noexcept
{
    return ValidName(identity.canonicalName)
        && identity.version > 0
        && source::IsValidSourceContentDigest(identity.implementationDigest);
}

bool operator==(
    const NormalizedSchemaIdentity& first,
    const NormalizedSchemaIdentity& second
) noexcept
{
    return first.canonicalName == second.canonicalName
        && first.version == second.version
        && first.contentDigest == second.contentDigest;
}

bool IsValidNormalizedSchemaIdentity(
    const NormalizedSchemaIdentity& identity
) noexcept
{
    return ValidName(identity.canonicalName)
        && identity.version > 0
        && source::IsValidSourceContentDigest(identity.contentDigest);
}

void NormalizedConsumption::Reset(
    const NormalizedExternalDocument& document
)
{
    members_.clear();
    members_.resize(document.nodes.size());
    total_ = 0;
    for (std::size_t at = 0; at < document.nodes.size(); ++at)
    {
        members_[at].assign(document.nodes[at].members.size(), false);
        total_ += document.nodes[at].members.size();
    }
}

void NormalizedConsumption::MarkMember(
    NormalizedNodeId node,
    std::size_t member
)
{
    if (node >= members_.size() || member >= members_[node].size())
    {
        return;
    }
    members_[node][member] = true;
}

void NormalizedConsumption::MarkSubtree(
    const NormalizedExternalDocument& document,
    NormalizedNodeId node
)
{
    if (node >= document.nodes.size() || node >= members_.size())
    {
        return;
    }
    // Depth-first over an arena, with a visited set rather than recursion
    // guarded only by depth: the node graph is validated acyclic before a
    // mapping ever runs, but this is also called from probe code on
    // documents that have not been through that check.
    std::vector<bool> seen(document.nodes.size(), false);
    std::vector<NormalizedNodeId> pending{node};
    while (!pending.empty())
    {
        const NormalizedNodeId current = pending.back();
        pending.pop_back();
        if (current >= document.nodes.size() || seen[current])
        {
            continue;
        }
        seen[current] = true;
        const NormalizedNode& value = document.nodes[current];
        for (std::size_t at = 0; at < value.members.size(); ++at)
        {
            MarkMember(current, at);
            pending.push_back(value.members[at].value);
        }
        for (const NormalizedNodeId item : value.items)
        {
            pending.push_back(item);
        }
    }
}

bool NormalizedConsumption::IsMemberConsumed(
    NormalizedNodeId node,
    std::size_t member
) const noexcept
{
    if (node >= members_.size() || member >= members_[node].size())
    {
        return false;
    }
    return members_[node][member];
}

std::size_t NormalizedConsumption::MemberCount() const noexcept
{
    return total_;
}

std::size_t NormalizedConsumption::ConsumedCount() const noexcept
{
    std::size_t consumed = 0;
    for (const std::vector<bool>& node : members_)
    {
        for (const bool marked : node)
        {
            consumed += marked ? 1u : 0u;
        }
    }
    return consumed;
}

std::vector<NormalizedUnconsumedMember> CollectUnconsumedMembers(
    const NormalizedExternalDocument& document,
    const NormalizedConsumption& consumption
)
{
    std::vector<NormalizedUnconsumedMember> unconsumed;
    for (std::size_t node = 0; node < document.nodes.size(); ++node)
    {
        const NormalizedNode& value = document.nodes[node];
        for (std::size_t at = 0; at < value.members.size(); ++at)
        {
            if (consumption.IsMemberConsumed(
                    static_cast<NormalizedNodeId>(node), at))
            {
                continue;
            }
            unconsumed.push_back({
                static_cast<NormalizedNodeId>(node),
                at,
                value.members[at].key,
                value.members[at].keySpan
            });
        }
    }
    return unconsumed;
}

bool SealNormalizedExternalDocument(
    NormalizedExternalDocument& document,
    std::string& message
)
{
    document.identity.kind = source::SourceDocumentKind::Normalized;
    document.identity.byteSize = static_cast<std::uint64_t>(
        document.canonicalBytes.size()
    );
    document.identity.contentDigest = source::ComputeSourceContentDigest(
        document.canonicalBytes
    );
    const source::SourceDocumentIdentity* existing =
        document.sourceMap.FindDocument(document.identity.id);
    const source::SourceDocumentRegisterResult registered =
        existing == nullptr
            ? document.sourceMap.RegisterDocument(document.identity)
            : document.sourceMap.ReplaceDocument(document.identity);
    if (registered != source::SourceDocumentRegisterResult::Added
        && registered != source::SourceDocumentRegisterResult::Replaced
        && registered != source::SourceDocumentRegisterResult::Duplicate)
    {
        message = "Normalized External Document identity conflicts with its Source Map";
        return false;
    }
    return ValidateNormalizedExternalDocument(document, message);
}

bool ValidateNormalizedExternalDocument(
    const NormalizedExternalDocument& document,
    std::string& message
)
{
    message.clear();
    if (!source::IsValidSourceDocumentIdentity(document.identity)
        || document.identity.kind != source::SourceDocumentKind::Normalized
        || !ValidName(document.corpus.canonicalName)
        || document.corpus.revision.empty()
        || !source::IsValidSourceContentDigest(
            document.corpus.contentDigest)
        || !IsValidExternalImporterIdentity(document.importer)
        || !IsValidNormalizedSchemaIdentity(document.schema)
        || document.identity.byteSize != document.canonicalBytes.size()
        || document.identity.contentDigest
            != source::ComputeSourceContentDigest(document.canonicalBytes)
        || document.root >= document.nodes.size())
    {
        message = "Normalized External Document identity or root is invalid";
        return false;
    }
    const source::SourceDocumentIdentity* registered =
        document.sourceMap.FindDocument(document.identity.id);
    if (registered == nullptr || *registered != document.identity)
    {
        message = "Normalized External Document is absent from its Source Map";
        return false;
    }
    if (!document.sourceMap.Validate(message))
    {
        return false;
    }

    std::vector<bool> reachable(document.nodes.size(), false);
    const auto visit = [&document, &reachable](
        const auto& self,
        NormalizedNodeId id
    ) -> bool
    {
        if (id >= document.nodes.size())
        {
            return false;
        }
        if (reachable[id])
        {
            return true;
        }
        reachable[id] = true;
        const NormalizedNode& node = document.nodes[id];
        for (NormalizedNodeId item : node.items)
        {
            if (!self(self, item))
            {
                return false;
            }
        }
        for (const NormalizedMember& member : node.members)
        {
            if (member.key.empty() || !self(self, member.value))
            {
                return false;
            }
        }
        return true;
    };
    if (!visit(visit, document.root))
    {
        message = "Normalized External Document contains an invalid node reference";
        return false;
    }

    for (std::size_t index = 0; index < document.nodes.size(); ++index)
    {
        const NormalizedNode& node = document.nodes[index];
        if (!reachable[index]
            || !node.span.IsValid()
            || node.span.begin.source != document.identity.id
            || node.span.end.offset > document.identity.byteSize
            || (!IsContainer(node.kind)
                && (!node.items.empty() || !node.members.empty()))
            || (node.kind == NormalizedNodeKind::List
                && !node.members.empty())
            || (node.kind == NormalizedNodeKind::Object
                && !node.items.empty()))
        {
            message = "Normalized External Document contains an invalid node";
            return false;
        }
        const std::vector<source::SourceTrace> traces =
            document.sourceMap.TraceToRoots(node.span);
        if (traces.empty())
        {
            message = "Normalized External Document node has no source provenance";
            return false;
        }
        for (const source::SourceTrace& trace : traces)
        {
            const source::SourceDocumentIdentity* root = trace.empty()
                ? nullptr
                : document.sourceMap.FindDocument(
                    trace.back().span.begin.source);
            if (root == nullptr
                || root->kind != source::SourceDocumentKind::External)
            {
                message = "Normalized External Document provenance does not end at an External source";
                return false;
            }
        }
        for (const NormalizedMember& member : node.members)
        {
            if (!member.keySpan.IsValid()
                || !member.span.IsValid()
                || member.keySpan.begin.source != document.identity.id
                || member.span.begin.source != document.identity.id
                || member.keySpan.end.offset > document.identity.byteSize
                || member.span.end.offset > document.identity.byteSize)
            {
                message = "Normalized External Document member span is invalid";
                return false;
            }
        }
    }
    return true;
}

ExternalImporterRegisterResult ExternalImporterRegistry::Register(
    ExternalImporterDefinition definition
)
{
    if (frozen_)
    {
        return ExternalImporterRegisterResult::Frozen;
    }
    if (!IsValidExternalImporterIdentity(definition.identity)
        || !IsValidNormalizedSchemaIdentity(definition.outputSchema)
        || definition.acceptedMediaTypes.empty()
        || !definition.import)
    {
        return ExternalImporterRegisterResult::Invalid;
    }
    std::sort(
        definition.acceptedMediaTypes.begin(),
        definition.acceptedMediaTypes.end()
    );
    if (definition.acceptedMediaTypes.front().empty()
        || std::adjacent_find(
            definition.acceptedMediaTypes.begin(),
            definition.acceptedMediaTypes.end())
            != definition.acceptedMediaTypes.end())
    {
        return ExternalImporterRegisterResult::Invalid;
    }
    const auto existing = std::find_if(
        definitions_.begin(),
        definitions_.end(),
        [&definition](const ExternalImporterDefinition& candidate)
        {
            return candidate.identity.canonicalName
                    == definition.identity.canonicalName
                && candidate.identity.version == definition.identity.version;
        }
    );
    if (existing != definitions_.end())
    {
        return ExternalImporterRegisterResult::Duplicate;
    }
    definitions_.push_back(std::move(definition));
    return ExternalImporterRegisterResult::Added;
}

void ExternalImporterRegistry::Freeze()
{
    std::sort(
        definitions_.begin(),
        definitions_.end(),
        [](const ExternalImporterDefinition& first,
           const ExternalImporterDefinition& second)
        {
            if (first.identity.canonicalName != second.identity.canonicalName)
            {
                return first.identity.canonicalName
                    < second.identity.canonicalName;
            }
            return first.identity.version < second.identity.version;
        }
    );
    frozen_ = true;
}

bool ExternalImporterRegistry::IsFrozen() const noexcept
{
    return frozen_;
}

const ExternalImporterDefinition* ExternalImporterRegistry::Find(
    const std::string& canonicalName,
    std::uint32_t version
) const noexcept
{
    const auto found = std::lower_bound(
        definitions_.begin(),
        definitions_.end(),
        std::make_pair(canonicalName, version),
        [](const ExternalImporterDefinition& definition,
           const std::pair<std::string, std::uint32_t>& value)
        {
            return definition.identity.canonicalName < value.first
                || (definition.identity.canonicalName == value.first
                    && definition.identity.version < value.second);
        }
    );
    return found != definitions_.end()
            && found->identity.canonicalName == canonicalName
            && found->identity.version == version
        ? &*found
        : nullptr;
}

ExternalImportReport ExternalImporterRegistry::Import(
    const std::string& canonicalName,
    std::uint32_t version,
    ExternalCorpusIdentity corpus,
    std::vector<ExternalDocument> documents,
    NormalizedExternalDocument& output,
    source::SourceDiagnosticBag& diagnostics
) const
{
    output = {};
    if (!frozen_)
    {
        return {
            ExternalImportStatus::RegistryNotFrozen,
            "External Importer Registry is not frozen"
        };
    }
    const ExternalImporterDefinition* importer = Find(canonicalName, version);
    if (importer == nullptr)
    {
        return {
            ExternalImportStatus::ImporterNotFound,
            "External Importer was not found"
        };
    }
    if (documents.empty())
    {
        return {
            ExternalImportStatus::InvalidInput,
            "External Import requires at least one document"
        };
    }
    std::set<std::pair<std::string, std::string>> identities;
    for (const ExternalDocument& document : documents)
    {
        std::string message;
        if (!ValidateExternalDocument(document, message)
            || !std::binary_search(
                importer->acceptedMediaTypes.begin(),
                importer->acceptedMediaTypes.end(),
                document.mediaType)
            || !identities.emplace(
                document.identity.canonicalPath,
                document.identity.revision).second)
        {
            return {ExternalImportStatus::InvalidInput, message.empty()
                ? "External Document media type or identity is invalid"
                : std::move(message)};
        }
    }
    std::sort(
        documents.begin(),
        documents.end(),
        [](const ExternalDocument& first, const ExternalDocument& second)
        {
            if (first.identity.canonicalPath
                != second.identity.canonicalPath)
            {
                return first.identity.canonicalPath
                    < second.identity.canonicalPath;
            }
            return first.identity.revision < second.identity.revision;
        }
    );
    if (!ValidateExternalCorpusIdentity(corpus, documents))
    {
        return {
            ExternalImportStatus::InvalidInput,
            "External Corpus identity does not match its documents"
        };
    }
    output.corpus = std::move(corpus);
    output.importer = importer->identity;
    output.schema = importer->outputSchema;
    if (!importer->import(documents, output, diagnostics)
        || diagnostics.HasErrors())
    {
        output = {};
        return {
            ExternalImportStatus::ImportRejected,
            "External Importer rejected the document set"
        };
    }
    std::string message;
    if (!(output.importer == importer->identity)
        || !(output.schema == importer->outputSchema)
        || !ValidateNormalizedExternalDocument(output, message))
    {
        output = {};
        return {ExternalImportStatus::InvalidOutput, std::move(message)};
    }
    return {ExternalImportStatus::Imported, {}};
}

}
