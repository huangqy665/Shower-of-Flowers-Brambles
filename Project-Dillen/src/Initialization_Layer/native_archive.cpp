#include "native_archive.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "native_assembly_binding.hpp"
#include "native_source_layout.hpp"
#include "source_buffer.hpp"

namespace dillen::initialization {

void Transfer(Archive& archive, parser::SourceBuffer& value)
{
    auto identity = value.Identity();
    auto encoding = value.Encoding();
    std::string physicalPath(value.PhysicalPath());
    std::string bytes(value.Bytes());
    archive(identity, encoding, physicalPath, bytes);
    if (!archive.Reading()) return;

    if (encoding == parser::SourceEncoding::Unknown)
    {
        if (identity != source::SourceDocumentIdentity{} || !physicalPath.empty() || !bytes.empty())
            throw std::runtime_error("Invalid default native source buffer");
        value = parser::SourceBuffer{};
        return;
    }

    value = parser::SourceBuffer(identity.id, identity.canonicalPath, std::move(physicalPath),
        std::move(bytes), encoding, identity.kind, identity.revision);
    if (value.Identity() != identity)
        throw std::runtime_error("Native source buffer identity mismatch");
}

namespace {

template<class Value>
void TransferSize(Archive& archive, std::vector<Value>& values)
{
    const auto count = archive.Count(values.size());
    if (archive.Reading()) values.resize(count);
}

template<class Value>
bool TransferPresence(Archive& archive, std::optional<Value>& value)
{
    bool present = value.has_value();
    archive(present);
    if (archive.Reading())
    {
        if (present) value.emplace();
        else value.reset();
    }
    return present;
}

template<class Object>
class SyntaxReferences
{
public:
    explicit SyntaxReferences(Archive& archive) : archive_(archive) {}

    void Add(const Object& object)
    {
        const auto count = archive_.Reading() ? objects_.size() : ids_.size();
        if (count >= std::numeric_limits<std::uint32_t>::max())
            throw std::runtime_error("Too many native syntax objects");
        if (archive_.Reading()) objects_.push_back(&object);
        else ids_.emplace(&object, static_cast<std::uint32_t>(count + 1));
    }

    void TransferPointer(const Object*& pointer) const
    {
        std::uint32_t id = 0;
        if (!archive_.Reading() && pointer)
        {
            const auto found = ids_.find(pointer);
            if (found == ids_.end())
                throw std::runtime_error("Native syntax reference outside its document");
            id = found->second;
        }
        archive_(id);
        if (archive_.Reading())
        {
            if (id > objects_.size())
                throw std::runtime_error("Invalid native syntax reference");
            pointer = id == 0 ? nullptr : objects_[id - 1];
        }
    }

private:
    Archive& archive_;
    std::unordered_map<const Object*, std::uint32_t> ids_;
    std::vector<const Object*> objects_;
};

using EntryReferences = SyntaxReferences<syntax::Entry>;

class TokenStorage
{
public:
    TokenStorage(Archive& archive, const parser::NativeSourceDocument& document)
        : archive_(archive), document_(document),
          original_(document.source ? document.source->Bytes() : std::string_view{})
    {
        if (archive_.Reading() || document_.delimitedStorage.empty()) return;
        cellIds_.reserve(document_.delimitedStorage.size());
        std::uint32_t index = 0;
        for (const auto& cell : document_.delimitedStorage)
            cellIds_.emplace(cell.data(), index++);
    }

    void TransferToken(syntax::Token& token) const
    {
        archive_(token.kind, token.span);
        auto backing = Backing::None;
        std::uint32_t offset = 0;
        std::uint32_t length = 0;
        std::uint32_t cell = 0;
        if (!archive_.Reading() && token.text.data())
        {
            if (Locate(original_, token.text, offset)) backing = Backing::Original;
            else if (Locate(document_.decodedBytes, token.text, offset)) backing = Backing::Decoded;
            else
            {
                const auto found = cellIds_.find(token.text.data());
                if (found == cellIds_.end() || document_.delimitedStorage[found->second].size() != token.text.size())
                    throw std::runtime_error("Native token text outside its document");
                backing = Backing::Cell;
                cell = found->second;
            }
            length = static_cast<std::uint32_t>(token.text.size());
        }
        archive_(backing);
        switch (backing)
        {
        case Backing::None:
            if (archive_.Reading()) token.text = {};
            break;
        case Backing::Cell:
            archive_(cell);
            if (cell >= document_.delimitedStorage.size())
                throw std::runtime_error("Invalid native delimited cell index");
            if (archive_.Reading()) token.text = document_.delimitedStorage[cell];
            break;
        case Backing::Original:
        case Backing::Decoded:
            archive_(offset, length);
            if (archive_.Reading())
            {
                const std::string_view bytes = backing == Backing::Original
                    ? original_ : std::string_view(document_.decodedBytes);
                if (!bytes.data() || offset > bytes.size() || length > bytes.size() - offset)
                    throw std::runtime_error("Invalid native token text range");
                token.text = bytes.substr(offset, length);
            }
            break;
        default:
            throw std::runtime_error("Invalid native token storage");
        }
    }

private:
    enum class Backing : std::uint8_t { None, Original, Decoded, Cell };

    static bool Locate(std::string_view bytes, std::string_view text, std::uint32_t& offset)
    {
        if (!bytes.data()) return false;
        const auto begin = reinterpret_cast<std::uintptr_t>(bytes.data());
        const auto address = reinterpret_cast<std::uintptr_t>(text.data());
        if (address < begin || address - begin > bytes.size()) return false;
        offset = static_cast<std::uint32_t>(address - begin);
        return text.size() <= bytes.size() - offset;
    }

    Archive& archive_;
    const parser::NativeSourceDocument& document_;
    std::string_view original_;
    std::unordered_map<const char*, std::uint32_t> cellIds_;
};

template<class Node, class Visitor>
void VisitSyntax(Node& root, Visitor visit)
{
    std::vector<Node*> pending{&root};
    while (!pending.empty())
    {
        auto* node = pending.back();
        pending.pop_back();
        visit(*node);
        for (const auto& entry : node->entries)
            if (entry.value) pending.push_back(entry.value.get());
    }
}

void TransferSyntax(Archive& archive, parser::NativeSourceDocument& document, EntryReferences* references)
{
    const TokenStorage storage(archive, document);
    TransferSize(archive, document.syntax.tokens);
    for (auto& token : document.syntax.tokens) storage.TransferToken(token);
    VisitSyntax(document.syntax.root, [&](syntax::Node& node)
    {
        archive(node.kind, node.span);
        storage.TransferToken(node.scalar);
        TransferSize(archive, node.entries);
        for (auto& entry : node.entries)
        {
            if (references) references->Add(entry);
            if (TransferPresence(archive, entry.key)) storage.TransferToken(*entry.key);
            archive(entry.relation, entry.span);
            bool present = entry.value != nullptr;
            archive(present);
            if (archive.Reading())
            {
                if (present) entry.value = std::make_unique<syntax::Node>();
                else entry.value.reset();
            }
        }
    });
}

void TransferTimeline(Archive& archive, parser::NativeStateTimeline& timeline, const EntryReferences& references)
{
    archive(timeline.subjectKey, timeline.layout, timeline.sourceSpan);
    TransferSize(archive, timeline.entries);
    for (auto& item : timeline.entries)
    {
        references.TransferPointer(item.entry);
        archive(item.date, item.invalidDate);
    }
}

void TransferPredicate(Archive& archive, parser::NativePredicate& root, const EntryReferences& references)
{
    std::vector<parser::NativePredicate*> pending{&root};
    while (!pending.empty())
    {
        auto* predicate = pending.back();
        pending.pop_back();
        archive(predicate->kind);
        references.TransferPointer(predicate->entry);
        TransferSize(archive, predicate->children);
        for (auto& child : predicate->children) pending.push_back(&child);
    }
}

void TransferFields(Archive& archive, std::vector<parser::NativeInteractionField>& fields,
    const EntryReferences& references)
{
    TransferSize(archive, fields);
    for (auto& field : fields)
    {
        archive(field.role);
        references.TransferPointer(field.entry);
        if (TransferPresence(archive, field.predicate))
            TransferPredicate(archive, *field.predicate, references);
    }
}

void TransferInteraction(Archive& archive, parser::NativeInteraction& interaction, const EntryReferences& references)
{
    archive(interaction.identity, interaction.choiceDataFields, interaction.layout, interaction.unavailableReason);
    references.TransferPointer(interaction.entry);
    TransferFields(archive, interaction.fields, references);
    TransferSize(archive, interaction.choices);
    for (auto& choice : interaction.choices)
    {
        archive(choice.identity, choice.identityValid);
        references.TransferPointer(choice.entry);
        TransferFields(archive, choice.fields, references);
    }
}

}

void Transfer(Archive& archive, authoring::NativeAssemblyCandidate& candidate)
{
    archive(candidate.document);
    TransferSize(archive, candidate.nodes);
    if (candidate.nodes.empty()) return;
    if (!candidate.document)
        throw std::runtime_error("Native assembly nodes without an owning document");

    SyntaxReferences<syntax::Node> nodes(archive);
    EntryReferences entries(archive);
    VisitSyntax(candidate.document->syntax.root, [&](const syntax::Node& node)
    {
        nodes.Add(node);
        for (const auto& entry : node.entries) entries.Add(entry);
    });
    for (auto& node : candidate.nodes)
    {
        archive(node.definition, node.parent);
        nodes.TransferPointer(node.source);
        TransferTimeline(archive, node.timeline, entries);
    }
}

void Transfer(Archive& archive, parser::NativeSourceDocument& value)
{
    if (archive.Reading()) value.SetOperators({});
    else if (value.SharedOperators())
        throw std::runtime_error("Native source operators must be detached before archiving");

    archive(value.source, value.decodedBytes, value.delimitedStorage, value.bindingName, value.contentType,
        value.structured, value.structuralIssues, value.definitionLayouts, value.stateLayout,
        value.assemblyLayout, value.reportUnavailableStructure);
    TransferSize(archive, value.interactions);
    TransferPresence(archive, value.state);
    TransferSize(archive, value.stateRecords);
    EntryReferences entries(archive);
    const bool referenced = !value.interactions.empty() || value.state || !value.stateRecords.empty();
    TransferSyntax(archive, value, referenced ? &entries : nullptr);
    for (auto& interaction : value.interactions) TransferInteraction(archive, interaction, entries);
    if (value.state) TransferTimeline(archive, *value.state, entries);
    for (auto& timeline : value.stateRecords) TransferTimeline(archive, timeline, entries);
}

void Transfer(Archive& archive, authoring::NativeAssemblySelection& value)
{
    archive(value.selector, value.layout, value.candidates);
}

}
