#include "native_interaction_panel.hpp"
#include "gui_binding_value.hpp"
#include "gui_query_publisher.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <set>
#include <utility>

namespace dillen::adapter {
namespace {

std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

bool ReserveItemIds(std::size_t count, std::uint64_t& first)
{
    static std::atomic<std::uint64_t> next{1};
    auto candidate = next.load(std::memory_order_relaxed);
    do
    {
        if (count > std::numeric_limits<std::uint64_t>::max() - candidate) return false;
        first = candidate;
    }
    while (!next.compare_exchange_weak(candidate, candidate + count, std::memory_order_relaxed));
    return true;
}

template<class Setter>
void ProjectData(const std::vector<parser::NativeInteractionField>& fields, bool caseInsensitive, Setter set)
{
    for (const auto& field : fields)
    {
        const auto* entry = field.entry;
        if (field.role != parser::NativeInteractionFieldRole::Data || !entry
            || !entry->key || !entry->relation
            || *entry->relation != syntax::RelationOperator::Assign
            || !entry->value || entry->value->kind != syntax::NodeKind::Scalar) continue;
        const auto& scalar = entry->value->scalar;
        const auto name = caseInsensitive ? Lower(std::string(entry->key->text)) : std::string(entry->key->text);
        set(name, scalar.kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(scalar.text) : std::string(scalar.text));
    }
}

}

struct NativeFieldProjection
{
    struct Field
    {
        std::string name;
        std::vector<std::string> path;
        enum class Kind { Text, Number, Flag } kind;
    };
    std::vector<Field> fields;

    void Publish(const syntax::Entry* root, bool insensitive, presentation::gui::GuiListItem& item) const
    {
        for (const auto& field : fields)
        {
            const auto* entry = root;
            for (const auto& part : field.path)
            {
                if (!entry || !entry->value || entry->value->kind != syntax::NodeKind::Block)
                { entry = nullptr; break; }
                const auto& children = entry->value->entries;
                entry = nullptr;
                for (const auto& child : children)
                {
                    if (!child.key || !child.relation || *child.relation != syntax::RelationOperator::Assign) continue;
                    const auto key = child.key->text;
                    if (key != part && (!insensitive || Lower(std::string(key)) != part)) continue;
                    if (entry) { entry = nullptr; break; }
                    entry = &child;
                }
            }
            if (!entry || !entry->value || entry->value->kind != syntax::NodeKind::Scalar) continue;
            const auto& token = entry->value->scalar;
            auto text = token.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
            if (field.kind == Field::Kind::Text) item.fields[field.name] = std::move(text);
            else if (field.kind == Field::Kind::Flag)
            {
                text = Lower(std::move(text));
                if (text == "yes" || text == "no") item.fields[field.name] = std::int64_t{text == "yes"};
            }
            else
            {
                double value = 0;
                const auto end = text.data() + text.size();
                const auto result = std::from_chars(text.data(), end, value);
                if (result.ec == std::errc{} && result.ptr == end && std::isfinite(value))
                    item.fields[field.name] = value;
            }
        }
    }
};

struct NativeInteractionOutline
{
    using Node = presentation_contract::PresentationAssetNode;
    using Localize = NativeInteractionBinding::Localize;
    struct Line
    {
        std::string mode, text, alternate, before, after, signField = "self";
        std::map<std::string, std::string> tokens;
        std::map<std::string, std::string> labels;
    };
    struct Outline
    {
        std::string name, root, scope, numberPrefix, numberSeparator, scopeSuffix;
        std::size_t scopeWidth = 0;
        std::map<std::string, Line> lines;
    };
    std::vector<Outline> outlines;
    std::map<std::string, std::string> references;

    bool Bind(const std::vector<Node>& content,
        const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>& documents, std::string& message)
    {
        const auto reject = [&](const Node& node, const std::string& reason) {
            message = "invalid interaction outline";
            if (node.span.begin.line)
                message += " at " + std::to_string(node.span.begin.line) + ":" + std::to_string(node.span.begin.column);
            message += " (" + node.key + "): " + reason;
            return false;
        };
        std::string referenceNamespace, referenceField;
        std::set<std::string> outputs;
        for (const auto& node : content)
        {
            if (!node.block) return reject(node, "expected a block");
            if (node.key == "reference")
            {
                if (!referenceNamespace.empty()) return reject(node, "duplicate reference");
                for (const auto& field : node.children)
                {
                    if (field.block || field.value.empty()) return reject(field, "expected a nonempty reference selector");
                    if (field.key == "namespace" && referenceNamespace.empty()) referenceNamespace = field.value;
                    else if (field.key == "field" && referenceField.empty()) referenceField = field.value;
                    else return reject(field, "unknown or duplicate reference selector");
                }
                if (referenceNamespace.empty() || referenceField.empty()) return reject(node, "expected namespace and field");
                continue;
            }
            if (node.key != "outline") return reject(node, "expected outline or reference");
            std::set<std::string> settings;
            auto& outline = outlines.emplace_back();
            for (const auto& child : node.children)
            {
                if (!child.block)
                {
                    if (child.value.empty() || !settings.insert(child.key).second)
                        return reject(child, "empty or duplicate setting in " + outline.name);
                    if (child.key == "name") outline.name = "projected." + child.value;
                    else if (child.key == "root") outline.root = child.value;
                    else if (child.key == "scope") outline.scope = child.value;
                    else if (child.key == "number_prefix") outline.numberPrefix = child.value;
                    else if (child.key == "number_separator") outline.numberSeparator = child.value;
                    else if (child.key == "scope_suffix") outline.scopeSuffix = child.value;
                    else if (child.key == "scope_width")
                    {
                        const auto end = child.value.data() + child.value.size();
                        const auto parsed = std::from_chars(child.value.data(), end, outline.scopeWidth);
                        if (parsed.ec != std::errc{} || parsed.ptr != end || !outline.scopeWidth)
                            return reject(child, "expected positive width, got " + child.value);
                    }
                    else return reject(child, "unknown setting in " + outline.name);
                    continue;
                }
                if (child.key != "line") return reject(child, "expected line in " + outline.name);
                Line line;
                std::string key;
                std::set<std::string> fields;
                for (const auto& field : child.children)
                {
                    if (field.block || field.value.empty() || !fields.insert(field.key).second)
                        return reject(field, "expected a unique nonempty scalar in " + outline.name + "/" + key);
                    if (field.key == "key") key = field.value;
                    else if (field.key == "text") line.text = field.value;
                    else if (field.key == "alternate") line.alternate = field.value;
                    else if (field.key == "mode")
                    {
                        line.mode = field.value;
                        if (line.mode != "invert" && line.mode != "group" && line.mode != "scope"
                            && line.mode != "boolean" && line.mode != "signed")
                            return reject(field, "unknown mode " + line.mode + " in " + outline.name + "/" + key);
                    }
                    else if (field.key == "before") line.before = field.value;
                    else if (field.key == "after") line.after = field.value;
                    else if (field.key == "sign_field") line.signField = field.value;
                    else if (field.key.rfind("label.", 0) == 0 && field.key.size() > 6)
                        line.labels.emplace(field.key.substr(6), field.value);
                    else if (field.key.rfind("token.", 0) == 0 && field.key.size() > 6)
                        line.tokens.emplace("$" + field.key.substr(6) + "$", field.value);
                    else return reject(field, "unknown field in " + outline.name + "/" + key);
                }
                if (key.empty()) return reject(child, "missing key in " + outline.name);
                if (!outline.lines.emplace(key, std::move(line)).second)
                    return reject(child, "duplicate key " + outline.name + "/" + key);
            }
            if (outline.name.empty() || outline.lines.empty()) return reject(node, "expected name and at least one line");
            if (!outputs.insert(outline.name).second) return reject(node, "duplicate output " + outline.name);
        }
        if (outlines.empty())
        { message = "invalid interaction outline: missing outline block"; return false; }
        if (!referenceNamespace.empty())
            for (const auto& document : documents)
            {
                if (!document || !document->structured) continue;
                for (const auto& interaction : document->interactions)
                    if (interaction.layout.identityNamespace == referenceNamespace)
                        ProjectData(interaction.fields, interaction.layout.caseInsensitive,
                            [&](const std::string& field, const std::string& value) {
                                if (field == referenceField && !references.emplace(interaction.identity, value).second)
                                    references[interaction.identity].clear();
                            });
            }
        return true;
    }

    static std::string Scalar(const syntax::Entry& entry)
    {
        if (!entry.value || entry.value->kind != syntax::NodeKind::Scalar) return {};
        const auto& token = entry.value->scalar;
        return token.kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
    }

    struct Renderer
    {
        const NativeInteractionOutline& binding;
        const Outline& outline;
        const Localize& localize;
        bool insensitive;
        std::string root;
        std::size_t remaining = 4096;

        std::string Key(const syntax::Entry& entry) const
        {
            if (!entry.key || !entry.relation || *entry.relation != syntax::RelationOperator::Assign || !entry.value)
                return {};
            std::string key(entry.key->text);
            return insensitive ? Lower(std::move(key)) : key;
        }

        std::string Argument(const std::string& selector, const syntax::Entry& entry, const std::string& scope) const
        {
            const auto colon = selector.find(':');
            const auto format = selector.substr(0, colon);
            const auto field = colon == std::string::npos ? selector : selector.substr(colon + 1);
            std::string value;
            if (field == "self") value = Scalar(entry);
            else if (field == "key") value = std::string(entry.key->text);
            else if (field == "scope") value = scope;
            else if (field == "root") value = root;
            else if (entry.value->kind == syntax::NodeKind::Block)
            {
                const syntax::Entry* match = nullptr;
                for (const auto& child : entry.value->entries)
                    if (Key(child) == field)
                    {
                        if (match) return {};
                        match = &child;
                    }
                if (match) value = Scalar(*match);
            }
            if (value.empty() || colon == std::string::npos) return value;
            if (format == "local") return localize(value);
            if (format == "label")
            {
                auto label = localize(value);
                return label.empty() ? value : label;
            }
            if (format == "number") return localize(outline.numberPrefix + value);
            if (format == "magnitude") return value.front() == '-' ? value.substr(1) : value;
            if (format == "reference")
            {
                const auto found = binding.references.find(value);
                return found == binding.references.end() ? std::string{} : localize(found->second);
            }
            return {};
        }

        std::string Render(const syntax::Entry& entry, const std::string& scope, bool inverted, unsigned depth,
            bool numbered = false)
        {
            if (!remaining || depth > 32) return {};
            --remaining;
            const auto key = Key(entry);
            if (key.empty()) return {};
            const bool block = entry.value->kind == syntax::NodeKind::Block;
            auto found = numbered ? outline.lines.find("numbered." + key) : outline.lines.end();
            if (found == outline.lines.end()) found = outline.lines.find(key);
            std::string label;
            bool group = false, changeScope = false, invert = false;
            if (found == outline.lines.end())
            {
                if (!block) return {};
                const std::string raw(entry.key->text);
                const auto separator = outline.numberSeparator.empty() ? std::string::npos : raw.rfind(outline.numberSeparator);
                const auto suffix = separator == std::string::npos ? raw : raw.substr(separator + outline.numberSeparator.size());
                numbered = !outline.numberPrefix.empty() && !suffix.empty()
                    && suffix.find_first_not_of("0123456789") == std::string::npos;
                if (numbered)
                    label = localize(outline.numberPrefix + suffix);
                else if ((raw.size() == outline.scopeWidth && raw.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == std::string::npos)
                    || (!outline.scopeSuffix.empty() && raw.size() > outline.scopeSuffix.size()
                        && raw.compare(raw.size() - outline.scopeSuffix.size(), outline.scopeSuffix.size(), outline.scopeSuffix) == 0))
                    label = localize(raw);
                if (label.empty() || label == raw) return {};
                changeScope = group = true;
            }
            else
            {
                const auto& line = found->second;
                invert = line.mode == "invert";
                changeScope = line.mode == "scope";
                if (changeScope) numbered = false;
                group = invert || changeScope || line.mode == "group";
                if (group && !block) return {};
                bool alternate = inverted && !group;
                if (line.mode == "boolean")
                {
                    const auto value = Lower(Scalar(entry));
                    if (value != "yes" && value != "no") return {};
                    alternate = inverted != (value == "no");
                }
                if (line.mode == "signed") alternate = Argument(line.signField, entry, scope).rfind("-", 0) == 0;
                const auto& text = alternate ? line.alternate : line.text;
                if (alternate && text.empty()) return {};
                if (!text.empty())
                {
                    label = localize(text);
                    if (label.empty()) return {};
                    for (const auto& token : line.tokens)
                    {
                        const auto value = token.second == "mapped" ? Mapped(line, entry, alternate)
                            : Argument(token.second, entry, scope);
                        if (value.empty()) return {};
                        for (auto pos = label.find(token.first); pos != std::string::npos;
                            pos = label.find(token.first, pos + value.size()))
                            label.replace(pos, token.first.size(), value);
                    }
                }
                for (const auto* field : {&line.before, &line.after})
                {
                    if (field->empty()) continue;
                    const auto value = *field == "mapped" ? Mapped(line, entry, alternate) : Argument(*field, entry, scope);
                    if (value.empty()) return {};
                    if (field == &line.before) label.insert(0, value);
                    else label += value;
                }
                while (!label.empty() && (label.back() == '\n' || label.back() == '\r')) label.pop_back();
            }
            const std::string indent(depth * 3, ' ');
            if (!group) return label.empty() ? std::string{} : indent + label + "\n";
            std::string body;
            for (const auto& child : entry.value->entries)
            {
                if (!remaining || body.size() >= 65536) break;
                body += Render(child, changeScope ? label : scope, inverted != invert, depth + (label.empty() ? 0u : 1u), numbered);
            }
            if (body.empty() || label.empty()) return body;
            return indent + label + ":\n" + body;
        }

        std::string Mapped(const Line& line, const syntax::Entry& entry, bool alternate) const
        {
            const auto label = line.labels.find(line.mode == "signed" ? (alternate ? "negative" : "positive") : Scalar(entry));
            return label == line.labels.end() ? std::string{} : localize(label->second);
        }
    };

    std::map<std::string, std::string> Project(const std::vector<parser::NativeInteractionField>& fields,
        bool insensitive, const Localize& localize, const presentation::gui::GuiDataRegistry* data) const
    {
        std::map<std::string, std::string> result;
        if (!localize) return result;
        for (const auto& outline : outlines)
        {
            Renderer renderer{*this, outline, localize, insensitive,
                data && !outline.scope.empty() ? localize(data->ResolveText(outline.scope)) : outline.scope};
            std::string text;
            for (const auto& field : fields)
            {
                if (!field.entry || !renderer.remaining || text.size() >= 65536) break;
                if (outline.root.empty())
                {
                    if (field.role == parser::NativeInteractionFieldRole::Effect)
                        text += renderer.Render(*field.entry, renderer.root, false, 0);
                }
                else if (renderer.Key(*field.entry) == outline.root && field.entry->value->kind == syntax::NodeKind::Block)
                    for (const auto& child : field.entry->value->entries)
                    {
                        if (!renderer.remaining || text.size() >= 65536) break;
                        text += renderer.Render(child, renderer.root, false, 0);
                    }
            }
            if (!text.empty())
            {
                text.pop_back();
                result.emplace(outline.name, std::move(text));
            }
        }
        return result;
    }
};

struct NativePendingAudience
{
    kernel::ComponentTypeId component;
    std::string guard, field, recipientRole, subjectRole;
    kernel::EntityTypeId recipientType, subjectType, requiredType;
    kernel::RelationTypeId relation;
    bool incoming = false;

    bool Allows(const runtime::PendingContextCall& call, const runtime::KernelRuntime& runtime) const
    {
        const auto& subject = call.arguments.subject;
        if (!subject || subject->kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
            || (requiredType && requiredType.value != subject->type)
            || (subject->type != recipientType.value && subject->type != subjectType.value)) return false;
        const auto& snapshot = runtime.Query();
        const auto* entity = snapshot.Entities().Find(kernel::EntityId{subject->id});
        if (!entity || entity->type.value != subject->type) return false;
        const auto& components = snapshot.Components();
        const auto& owners = components.FindOwners(component);
        if (owners.size() != 1) return false;
        const auto* record = components.Find(owners.front(), component);
        if (!record) return false;
        const auto* layout = runtime.Catalog().FindComponentLayout(component, record->schemaVersion);
        if (!layout) return false;
        const auto guardSlot = layout->fieldSlotsByName.find(guard);
        const auto fieldSlot = layout->fieldSlotsByName.find(field);
        if (guardSlot == layout->fieldSlotsByName.end() || fieldSlot == layout->fieldSlotsByName.end()) return false;
        const auto* ready = components.FindField(owners.front(), component, guardSlot->second);
        if (!ready || *ready != kernel::MechanismValue(true)) return false;
        const auto* value = components.FindField(owners.front(), component, fieldSlot->second);
        const auto* recipient = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
        if (!recipient || recipient->kind != kernel::MechanismReferenceKind::Entity
            || recipient->type != recipientType.value) return false;
        if (entity->type == recipientType) return entity->id.value == recipient->value;
        if (!recipientRole.empty())
        {
            const auto* program = runtime.Catalog().FindContextProgram(call.program);
            if (!program || program->subject.referenceType != subjectType.value
                || call.arguments.roles.size() > program->subject.roles.size()) return false;
            const auto& roles = program->subject.roles;
            if (!subjectRole.empty())
            {
                const auto bound = std::find_if(roles.begin(), roles.end(),
                    [&](const auto& candidate) { return candidate.schema.name == subjectRole; });
                if (bound == roles.end() || bound->schema.referenceKind != kernel::MechanismReferenceKind::Entity
                    || bound->schema.referenceType != subjectType.value || bound->schema.maximumCount != 1) return false;
                const auto slot = static_cast<std::size_t>(bound - roles.begin());
                if (slot < call.arguments.roles.size() && call.arguments.roles[slot] && !call.arguments.roles[slot]->empty())
                {
                    const auto& members = *call.arguments.roles[slot];
                    if (members.size() != 1 || members.front() != kernel::MechanismReference{
                        kernel::MechanismReferenceKind::Entity, subject->type, subject->id}) return false;
                }
                else if (bound->schema.minimumCount != 0) return false;
            }
            const auto role = std::find_if(roles.begin(), roles.end(),
                [&](const auto& candidate) { return candidate.schema.name == recipientRole; });
            if (role == roles.end() || role->schema.referenceKind != kernel::MechanismReferenceKind::Entity
                || role->schema.referenceType != recipientType.value || role->schema.maximumCount != 1) return false;
            const auto index = static_cast<std::size_t>(role - roles.begin());
            if (index < call.arguments.roles.size() && call.arguments.roles[index] && !call.arguments.roles[index]->empty())
            {
                const auto& members = *call.arguments.roles[index];
                if (members.size() != 1 || members.front() != *recipient) return false;
                const auto* target = snapshot.Entities().Find(kernel::EntityId{recipient->value});
                return target && target->type == recipientType;
            }
            if (role->schema.minimumCount != 0) return false;
        }
        const auto& relations = snapshot.Relations();
        const auto& edges = incoming ? relations.Incoming(relation, entity->id) : relations.Outgoing(relation, entity->id);
        if (edges.size() != 1) return false;
        const auto* edge = relations.Find(edges.front());
        if (!edge) return false;
        const auto endpoint = incoming ? edge->source : edge->target;
        if (endpoint.value != recipient->value) return false;
        const auto* target = snapshot.Entities().Find(endpoint);
        return target && target->type == recipientType;
    }
};

bool NativeInteractionPanel::Open(
    std::shared_ptr<const parser::NativeSourceDocument> document,
    std::size_t interactionIndex,
    NativeInteractionPanelSpec spec,
    runtime::SemanticEffectArguments arguments,
    std::string& message
)
{
    Close();
    document_.reset();
    contextQueries_.reset();
    data_.Clear();
    itemIds_.clear();
    program_ = {};
    message.clear();
    message_ = "interaction is not executable until refreshed";
    if (!document || !document->structured || interactionIndex >= document->interactions.size()
        || spec.dataPrefix.empty() || spec.windowName.empty() || spec.choiceListName.empty()
        || spec.choiceListSource.empty() || spec.choiceAction.empty())
    {
        message = message_ = "panel requires a structured interaction and explicit GUI bindings";
        return false;
    }
    if (spec.contextQueries && !spec.contextPlan)
    {
        message = message_ = "missing prepared interaction queries";
        return false;
    }
    const auto& interaction = document->interactions[interactionIndex];
    if ((spec.submitWithoutChoice && !interaction.choices.empty())
        || (!spec.directSubmitWidget.empty() && !spec.submitWithoutChoice))
    {
        message = message_ = "direct submission cannot replace declared choices";
        return false;
    }
    std::uint64_t firstItemId = 0;
    const auto itemCount = spec.submitWithoutChoice ? std::size_t{1} : interaction.choices.size();
    if (!ReserveItemIds(itemCount, firstItemId))
    {
        message = message_ = "panel item identity space exhausted";
        return false;
    }
    document_ = std::move(document);
    interactionIndex_ = interactionIndex;
    spec_ = std::move(spec);
    arguments_ = std::move(arguments);
    open_ = true;
    visible_ = spec_.visibilityPredicate.empty() && !spec_.hideIneligible;
    for (std::size_t index = 0; index < itemCount; ++index)
        itemIds_.push_back(firstItemId + index);
    ProjectData(interaction.fields, interaction.layout.caseInsensitive, [&](std::string name, std::string value) {
        data_.Set(spec_.dataPrefix + ".fields." + name, std::move(value));
    });
    data_.Set(spec_.dataPrefix + ".identity", interaction.identity);
    data_.Set(spec_.dataPrefix + ".window", spec_.windowName);
    if (!spec_.title.empty()) data_.Set(spec_.dataPrefix + ".title", std::move(spec_.title));
    if (!spec_.description.empty()) data_.Set(spec_.dataPrefix + ".description", std::move(spec_.description));
    PublishChoices(false);
    return true;
}

bool NativeInteractionPanel::ValidateProgram(const kernel::FrozenRuntimeCatalog& catalog)
{
    program_ = {};
    choiceEntries_.clear();
    const auto* interaction = Interaction();
    if (!open_ || !interaction || !interaction->entry)
    {
        message_ = "panel is closed";
        return false;
    }
    if (!interaction->unavailableReason.empty())
    {
        message_ = interaction->unavailableReason;
        return false;
    }
    if (interaction->layout.identityNamespace.empty() || interaction->identity.empty()
        || interaction->layout.identityNamespace.find("::") != std::string::npos
        || interaction->identity.find("::") != std::string::npos)
    {
        message_ = "interaction has no executable identity declaration";
        return false;
    }
    const auto program = kernel::StableContextProgramId(
        interaction->layout.identityNamespace + "::" + interaction->identity);
    const auto* compiled = catalog.FindContextProgram(program);
    if (!compiled)
    {
        message_ = "interaction semantics are not registered in the frozen catalog";
        return false;
    }
    const auto* source = catalog.SourceProvenance().FindDocument(compiled->sourceSpan.begin.source);
    if (!source || !document_->source || !dillen::source::SameStableSource(*source, document_->source->Identity())
        || compiled->sourceSpan.begin.offset != interaction->entry->span.begin.offset
        || compiled->sourceSpan.end.offset != interaction->entry->span.end.offset)
    {
        message_ = "displayed interaction does not match the registered source";
        return false;
    }
    std::set<kernel::ContextEntryId> entries;
    if (spec_.submitWithoutChoice)
    {
        if (!interaction->choices.empty() || compiled->entries.size() != 1 || compiled->entries.front().id)
        {
            message_ = "direct submission requires exactly one registered unnamed entry";
            return false;
        }
        program_ = program;
        return true;
    }
    if (interaction->choices.empty() || compiled->entries.size() != interaction->choices.size())
    {
        message_ = "panel requires registered explicit choices";
        return false;
    }
    const bool indexed = interaction->layout.HasChoiceIndexFallback();
    for (const auto& choice : interaction->choices)
    {
        const auto expected = choice.identityValid && choice.identity.find("::") == std::string::npos
            ? kernel::StableContextEntryId(program, choice.identity) : kernel::ContextEntryId{};
        const auto match = std::find_if(compiled->entries.begin(), compiled->entries.end(),
            [&](const auto& candidate) {
                if (candidate.id != expected) return false;
                if (!indexed) return true;
                const auto& span = candidate.transaction.effects.block.sourceSpan;
                return choice.entry && span.begin.source == compiled->sourceSpan.begin.source
                    && span.begin.offset == choice.entry->span.begin.offset
                    && span.end.offset == choice.entry->span.end.offset;
            });
        if (match == compiled->entries.end() || !match->id || !entries.insert(match->id).second)
        {
            message_ = "choice identity is missing, ambiguous or not registered";
            return false;
        }
        choiceEntries_.push_back(match->id);
    }
    program_ = program;
    return true;
}

bool NativeInteractionPanel::Refresh(
    const runtime::KernelRuntime& runtime,
    const kernel::AlgorithmExecutionPolicy& policy
)
{
    if (!open_) return false;
    bool enabled = ValidateProgram(runtime.Catalog());
    eligibility_ = {};
    visible_ = spec_.visibilityPredicate.empty();
    if (spec_.contextCallSequence)
    {
        runtime::PendingContextCall call;
        if (!enabled || !runtime.FindContextCall(spec_.contextCallSequence, call) || call.program != program_
            || call.dueTick > runtime.Query().Tick()
            || (spec_.pendingAudience && !spec_.pendingAudience->Allows(call, runtime)))
        {
            if (enabled) message_ = "pending context call is missing, mismatched, not due or not addressed to this recipient";
            if (spec_.pendingAudience)
            {
                open_ = false;
                visible_ = false;
                arguments_ = {};
                data_.Clear();
                return false;
            }
            enabled = false;
        }
        else arguments_ = std::move(call.arguments);
    }
    if (enabled && !spec_.visibilityPredicate.empty())
    {
        const auto visibility = runtime.QueryContextPredicate(program_,
            kernel::StableContextPredicateId(program_, spec_.visibilityPredicate), arguments_, policy);
        visible_ = visibility.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
        if (!visible_)
        {
            eligibility_ = visibility;
            message_ = visibility.message.empty() ? "interaction visibility check rejected the invocation" : visibility.message;
            enabled = false;
        }
    }
    if (enabled)
    {
        eligibility_ = spec_.contextCallSequence ? runtime.CheckContextCall(spec_.contextCallSequence, policy)
            : runtime.CheckContextProgram(program_, arguments_, policy);
        enabled = eligibility_.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
        message_ = enabled ? std::string{} : eligibility_.message.empty()
            ? "interaction eligibility check rejected the invocation" : eligibility_.message;
    }
    if (spec_.hideIneligible && !enabled) visible_ = false;
    const bool inspectable = visible_ && spec_.submitWithoutChoice
        && eligibility_.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch;
    if (spec_.contextQueries && (enabled || inspectable)) PublishContext(runtime, policy);
    PublishChoices(enabled);
    return enabled;
}

void NativeInteractionPanel::PublishContext(const runtime::KernelRuntime& runtime,
    const kernel::AlgorithmExecutionPolicy& policy)
{
    const auto& asset = *spec_.contextQueries;
    kernel::MechanismValue::Object inputs;
    if (spec_.submitWithoutChoice && spec_.rowFields)
    {
        presentation::gui::GuiListItem projected;
        const auto* interaction = Interaction();
        spec_.rowFields->Publish(interaction->entry, interaction->layout.caseInsensitive, projected);
        bool independent = false;
        for (const auto& query : asset.queries)
        {
            if (query.binding.inputs.empty()) independent = true;
            for (const auto& input : query.binding.inputs)
                if (const auto* value = projected.Find("projected." + input.name))
                    inputs.emplace(input.name, GuiBindingValue(*value));
        }
        if (!independent && inputs.empty()) return;
    }
    if (!contextQueries_) contextQueries_ = std::make_shared<GuiQueryPublisher>(*spec_.contextPlan);
    std::map<std::string, runtime::QuerySubject> subjects;
    if (arguments_.subject && arguments_.subject->kind == kernel::AlgorithmSemanticScopeSubjectKind::Entity)
        subjects.emplace(asset.properties.at("subject_role"),
            runtime::QuerySubject{kernel::QuerySubjectKind::Entity, arguments_.subject->id});
    const auto& roles = runtime.Catalog().FindContextProgram(program_)->subject.roles;
    for (std::size_t index = 0; index < roles.size() && index < arguments_.roles.size(); ++index)
    {
        const auto& members = arguments_.roles[index];
        if (members && members->size() == 1 && members->front().kind == kernel::MechanismReferenceKind::Entity)
            subjects.emplace(roles[index].schema.name,
                runtime::QuerySubject{kernel::QuerySubjectKind::Entity, members->front().value});
    }
    contextQueries_->Publish(runtime.Query(), runtime.Catalog(), subjects, data_, policy, inputs);
}

void NativeInteractionPanel::PublishChoices(bool enabled)
{
    const bool interactive = open_ && visible_ && (enabled || (spec_.allowPreviewInteraction && !program_));
    presentation::gui::GuiListModel model;
    if (const auto* interaction = Interaction(); open_ && interaction)
    {
        if (spec_.submitWithoutChoice)
        {
            presentation::gui::GuiListItem item;
            item.id = itemIds_.front();
            item.fields["enabled"] = interactive;
            item.fields["eligible"] = enabled && visible_;
            item.fields["blocked"] = visible_ && !enabled;
            item.fields["visible"] = open_ && visible_;
            item.fields["identity"] = interaction->identity;
            ProjectData(interaction->fields, interaction->layout.caseInsensitive, [&](std::string name, std::string value) {
                item.fields["fields." + name] = std::move(value);
            });
            model.items.push_back(std::move(item));
        }
        for (std::size_t index = 0; index < interaction->choices.size(); ++index)
        {
            presentation::gui::GuiListItem item;
            item.id = itemIds_[index];
            item.fields["enabled"] = interactive;
            item.fields["eligible"] = enabled && visible_;
            item.fields["blocked"] = visible_ && !enabled;
            if (index < spec_.choiceText.size())
                for (const auto& field : spec_.choiceText[index]) item.fields[field.first] = field.second;
            if (spec_.choiceStride)
            {
                item.fields["offset_x"] = std::int64_t{0};
                item.fields["offset_y"] = spec_.choiceLastOffset
                    - static_cast<std::int64_t>(itemIds_.size() - index - 1) * spec_.choiceStride;
            }
            if (spec_.rowFields)
                spec_.rowFields->Publish(interaction->choices[index].entry, interaction->layout.caseInsensitive, item);
            if (spec_.contextQueries)
                for (const auto& query : spec_.contextQueries->queries)
                    if (data_.ResolveBool(query.name + ".available"))
                        if (const auto* value = data_.Find(query.name)) item.fields[query.name] = *value;
            ProjectData(interaction->choices[index].fields, interaction->layout.caseInsensitive, [&](std::string name, std::string value) {
                item.fields["fields." + name] = std::move(value);
            });
            model.items.push_back(std::move(item));
        }
    }
    if (!spec_.dataPrefix.empty())
    {
        data_.Set(spec_.dataPrefix + ".open", open_ && visible_);
        data_.Set(spec_.dataPrefix + ".ready", enabled && open_);
        data_.Set(spec_.dataPrefix + ".eligible", enabled && open_ && visible_);
        data_.Set(spec_.dataPrefix + ".blocked", !enabled && open_ && visible_);
        data_.Set(spec_.dataPrefix + ".visible", visible_ && open_);
        data_.Set(spec_.dataPrefix + ".interactive", interactive);
        data_.Set(spec_.dataPrefix + ".reason", message_);
        data_.SetList(spec_.choiceListSource, std::move(model));
    }
}

runtime::SemanticTransactionResult NativeInteractionPanel::Submit(
    const presentation::gui::GuiActionContext& action,
    runtime::KernelRuntime& runtime,
    std::uint64_t currentTick,
    const kernel::AlgorithmExecutionPolicy& policy
)
{
    runtime::SemanticTransactionResult result;
    result.precondition.message = "action does not identify an open panel choice";
    if (!open_ || action.action != spec_.choiceAction || action.phase != "click"
        || action.windowName != spec_.windowName || action.listName != spec_.choiceListName
        || (!spec_.directSubmitWidget.empty() && action.widgetName != spec_.directSubmitWidget)
        || !action.hasListItemId) return result;
    const auto selected = std::find(itemIds_.begin(), itemIds_.end(), action.listItemId);
    if (selected == itemIds_.end()) return result;
    const auto index = static_cast<std::size_t>(selected - itemIds_.begin());
    if (!Refresh(runtime, policy))
    {
        if (program_)
        {
            result.status = runtime::SemanticTransactionStatus::PreconditionRejected;
            result.precondition = eligibility_;
        }
        result.precondition.message = message_;
        return result;
    }
    const auto entry = spec_.submitWithoutChoice ? std::optional<kernel::ContextEntryId>{}
        : std::optional<kernel::ContextEntryId>{choiceEntries_[index]};
    if (spec_.contextCallSequence && currentTick != runtime.Query().Tick())
    {
        result.status = runtime::SemanticTransactionStatus::TickRegression;
        result.precondition.message = "pending context call requires the current authoritative tick";
        return result;
    }
    result = spec_.contextCallSequence ? runtime.ApplyContextCall(spec_.contextCallSequence, entry, policy)
        : runtime.ApplyContextProgram(program_, entry, arguments_, currentTick, policy);
    if (result) Close();
    else
    {
        Refresh(runtime, policy);
        message_ = !result.effects.message.empty() ? result.effects.message
            : !result.precondition.message.empty() ? result.precondition.message
            : "interaction transaction was rejected";
        data_.Set(spec_.dataPrefix + ".reason", message_);
    }
    return result;
}

std::vector<presentation::gui::GuiResolvedWidget> NativeInteractionPanel::ResolveWidgets(
    const presentation::gui::GuiWindowRuntime& window,
    const presentation::gui::GuiLayoutContext& context,
    const presentation::gui::GuiListRuntimeState& listState,
    const presentation::gui::GuiRuntimeInputState& inputState
) const
{
    if (!open_ || !window.IsBound() || window.Name() != spec_.windowName) return {};
    auto widgets = window.ResolveLayout(context);
    if (!spec_.directSubmitWidget.empty())
    {
        const auto count = std::count_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return widget.definition && widget.definition->name == spec_.directSubmitWidget
                && widget.definition->type == presentation::gui::WidgetType::Button;
        });
        for (auto& widget : widgets)
        {
            widget.visible = widget.visible && visible_;
            if (!widget.definition || widget.definition->name != spec_.directSubmitWidget) continue;
            widget.enabled = widget.enabled && count == 1 && data_.ResolveBool(spec_.dataPrefix + ".interactive");
            widget.listName = spec_.choiceListName;
            widget.listIndex = 0;
            widget.listItemId = itemIds_.front();
        }
        return widgets;
    }
    presentation::gui::GuiListBinding binding;
    const auto* model = data_.FindList(spec_.choiceListSource);
    if (!model || !window.ResolveListBinding(spec_.choiceListName, binding, context)) return widgets;
    const auto templateWidget = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
        return widget.definition && widget.definition->name == binding.templateName;
    });
    if (templateWidget == widgets.end()) return widgets;
    const auto prototype = *templateWidget;
    std::size_t nextOrder = 0;
    for (const auto& widget : widgets) nextOrder = std::max(nextOrder, widget.order + 1);
    std::set<const presentation::gui::WidgetDefinition*> templates;
    std::function<void(const presentation::gui::WidgetDefinition&)> collect = [&](const auto& definition) {
        templates.insert(&definition);
        for (const auto& child : definition.children) collect(child);
    };
    collect(*prototype.definition);
    widgets.erase(std::remove_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
        return templates.count(widget.definition) != 0;
    }), widgets.end());
    const auto layout = window.BuildListRuntimeLayout(spec_.choiceListName, *model, listState, inputState, context);
    for (const auto& item : layout.items)
    {
        auto widget = prototype;
        widget.definition = item.definition;
        widget.rect = item.rect;
        widget.rect.y -= layout.scrollOffset;
        widget.visible = item.visible && widget.rect.y < layout.viewport.y + layout.viewport.height
            && widget.rect.y + widget.rect.height > layout.viewport.y;
        widget.enabled = item.enabled;
        widget.zOrder = item.zOrder;
        widget.order = nextOrder++;
        widget.listName = spec_.choiceListName;
        widget.listIndex = static_cast<int>(item.itemIndex);
        widget.listItemId = item.itemId;
        widget.spriteName = item.normalSpriteName;
        widget.clipRect = layout.viewport;
        widget.hasClipRect = true;
        widgets.push_back(std::move(widget));
    }
    std::stable_sort(widgets.begin(), widgets.end(), [](const auto& first, const auto& second) {
        return first.zOrder < second.zOrder
            || (first.zOrder == second.zOrder && first.order < second.order);
    });
    return widgets;
}

std::vector<presentation::gui::GuiTextCommand> NativeInteractionPanel::BuildTextCommands(
    const presentation::gui::GuiWindowRuntime& window,
    const presentation::gui::GuiLayoutContext& context,
    const presentation::gui::GuiListRuntimeState& listState
) const
{
    if (!open_ || !window.IsBound() || window.Name() != spec_.windowName) return {};
    auto commands = window.BuildTextCommands(context);
    if (!spec_.directSubmitWidget.empty()) return visible_ ? commands : std::vector<presentation::gui::GuiTextCommand>{};
    presentation::gui::GuiListBinding binding;
    const auto* model = data_.FindList(spec_.choiceListSource);
    if (!model || !window.ResolveListBinding(spec_.choiceListName, binding, context)) return commands;
    const auto widgets = window.ResolveLayout(context);
    const auto prototype = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
        return widget.definition && widget.definition->name == binding.templateName;
    });
    if (prototype == widgets.end()) return commands;
    std::set<const presentation::gui::WidgetDefinition*> templates;
    std::function<void(const presentation::gui::WidgetDefinition&)> collect = [&](const auto& definition) {
        templates.insert(&definition);
        for (const auto& child : definition.children) collect(child);
    };
    collect(*prototype->definition);
    commands.erase(std::remove_if(commands.begin(), commands.end(), [&](const auto& command) {
        return templates.count(command.definition) != 0;
    }), commands.end());
    const auto layout = window.BuildListRuntimeLayout(spec_.choiceListName, *model, listState, {}, context);
    for (auto command : window.BuildListTextCommands(spec_.choiceListName, context))
    {
        command.rect.y -= layout.scrollOffset;
        const auto row = std::find_if(layout.items.begin(), layout.items.end(), [&](const auto& item) {
            return item.itemId == command.listItemId && static_cast<int>(item.itemIndex) == command.listIndex;
        });
        if (row == layout.items.end() || !row->visible
            || command.rect.y >= layout.viewport.y + layout.viewport.height
            || command.rect.y + command.rect.height <= layout.viewport.y) continue;
        command.clipRect = layout.viewport;
        command.hasClipRect = true;
        commands.push_back(std::move(command));
    }
    std::stable_sort(commands.begin(), commands.end(), [](const auto& first, const auto& second) {
        return first.zOrder < second.zOrder;
    });
    return commands;
}

void NativeInteractionPanel::Close()
{
    open_ = false;
    visible_ = false;
    data_.Clear();
    message_ = "panel is closed";
    PublishChoices(false);
}

const parser::NativeInteraction* NativeInteractionPanel::Interaction() const noexcept
{
    return document_ ? &document_->interactions[interactionIndex_] : nullptr;
}

const presentation::gui::GuiDataRegistry& NativeInteractionPanel::Data() const noexcept
{
    return data_;
}

void NativeInteractionPanel::Project(presentation::gui::GuiDataRegistry& destination, bool remove) const
{
    const auto* interaction = Interaction();
    if (!interaction) return;
    const auto scalar = [&](const std::string& suffix) {
        const auto key = spec_.dataPrefix + "." + suffix;
        const auto* value = data_.Find(key);
        if (value && !remove) destination.Set(key, *value);
        else destination.Remove(key);
    };
    for (const auto* suffix : {"open", "identity", "window", "title", "description", "ready", "eligible", "blocked", "visible", "interactive", "reason"})
        scalar(suffix);
    if (spec_.contextQueries)
        for (const auto& query : spec_.contextQueries->queries)
        {
            const auto suffix = query.name.substr(spec_.dataPrefix.size() + 1);
            scalar(suffix);
            scalar(suffix + ".available");
        }
    ProjectData(interaction->fields, interaction->layout.caseInsensitive, [&](const auto& name, const auto&) {
        scalar("fields." + name);
    });
    const auto* choices = data_.FindList(spec_.choiceListSource);
    if (choices && !remove)
    {
        const auto* previous = destination.FindList(spec_.choiceListSource);
        if (!previous || *previous != *choices)
        {
            auto next = *choices;
            next.revision = previous ? previous->revision + 1 : 1;
            destination.SetList(spec_.choiceListSource, std::move(next));
        }
    }
    else destination.RemoveList(spec_.choiceListSource);
}

const std::string& NativeInteractionPanel::Message() const noexcept
{
    return message_;
}

bool NativeInteractionBinding::Bind(const presentation_contract::PresentationAsset& asset,
    const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>& documents,
    const kernel::FrozenRuntimeCatalog& catalog, std::string& message)
{
    message.clear();
    if (asset.kind != "gui_interaction_binding")
    { message = "interaction binding requires an explicit declaration"; return false; }
    NativeInteractionBinding candidate;
    const auto property = [&](const char* key) {
        const auto found = asset.properties.find(key);
        return found == asset.properties.end() ? std::string{} : found->second;
    };
    const std::set<std::string> allowed{
        "content_type", "namespace", "list", "subject_role", "subject_type", "data_prefix", "window",
        "choice_last_offset", "choice_stride", "pending_subject_role", "layout_role", "layout_binding",
        "pending_recipient_component", "pending_recipient_guard", "pending_recipient_field", "pending_recipient_type",
        "pending_recipient_role", "pending_subject_type", "pending_relation", "pending_direction",
        "choice_list", "choice_source", "choice_action", "visibility_predicate",
        "direct_submit_widget", "submit_without_choice", "title_field", "description_field",
        "inspection_list", "inspection_open",
        "title_suffix", "description_suffix", "inspect_disabled", "hide_ineligible", "directory_order", "directory_refresh"};
    auto projections = std::make_shared<NativeFieldProjection>();
    for (const auto& entry : asset.properties)
    {
        if (entry.first.rfind("role.", 0) == 0 && entry.first.size() > 5 && !entry.second.empty())
            candidate.roles_.emplace(entry.first.substr(5), entry.second);
        else if (entry.first.rfind("row_field.", 0) == 0 || entry.first.rfind("row_number.", 0) == 0
            || entry.first.rfind("row_flag.", 0) == 0)
        {
            using Field = NativeFieldProjection::Field;
            const auto kind = entry.first.rfind("row_number.", 0) == 0 ? Field::Kind::Number
                : entry.first.rfind("row_flag.", 0) == 0 ? Field::Kind::Flag : Field::Kind::Text;
            const auto name = entry.first.substr(entry.first.find('.') + 1);
            if (name.empty() || entry.second.empty() || entry.second.back() == '/'
                || std::any_of(projections->fields.begin(), projections->fields.end(),
                    [&](const auto& field) { return field.name == "projected." + name; }))
            { message = "invalid interaction field projection: " + name; return false; }
            auto& field = projections->fields.emplace_back(Field{"projected." + name, {}, kind});
            for (std::size_t start = 0; start < entry.second.size();)
            {
                const auto end = entry.second.find('/', start);
                if (end == start) { message = "empty interaction field path segment"; return false; }
                field.path.push_back(entry.second.substr(start, end - start));
                if (end == std::string::npos) break;
                start = end + 1;
            }
        }
        else if (!allowed.count(entry.first))
        { message = "unknown interaction binding property: " + entry.first; return false; }
    }
    if (!projections->fields.empty()) candidate.spec_.rowFields = std::move(projections);
    if (!asset.content.empty())
    {
        auto outline = std::make_shared<NativeInteractionOutline>();
        if (!outline->Bind(asset.content, documents, message)) return false;
        candidate.outline_ = std::move(outline);
    }
    candidate.listName_ = property("list");
    candidate.subject_ = property("subject_role");
    const auto subjectType = property("subject_type");
    if (asset.properties.count("subject_type") && subjectType.empty())
    { message = "empty interaction subject type"; return false; }
    if (std::any_of(asset.properties.begin(), asset.properties.end(),
            [](const auto& entry) { return entry.first.rfind("pending_", 0) == 0; }))
    {
        auto audience = std::make_shared<NativePendingAudience>();
        const auto component = property("pending_recipient_component");
        const auto recipient = property("pending_recipient_type");
        const auto subject = property("pending_subject_type");
        const auto relation = property("pending_relation");
        const auto direction = property("pending_direction");
        audience->guard = property("pending_recipient_guard");
        audience->field = property("pending_recipient_field");
        audience->recipientRole = property("pending_recipient_role");
        audience->subjectRole = property("pending_subject_role");
        if (component.empty() || recipient.empty() || audience->guard.empty() || audience->field.empty()
            || (!subjectType.empty() && subjectType != recipient && subjectType != subject)
            || audience->guard == audience->field || recipient == subject
            || (asset.properties.count("pending_recipient_role") && (audience->recipientRole.empty() || subject.empty()))
            || (asset.properties.count("pending_subject_role") && (audience->subjectRole.empty() || audience->recipientRole.empty()))
            || (subject.empty() ? !relation.empty() || !direction.empty()
                : relation.empty() || (direction != "incoming" && direction != "outgoing")))
        { message = "invalid pending recipient or relation declaration"; return false; }
        audience->component = kernel::StableComponentTypeId(component);
        audience->recipientType = kernel::StableEntityTypeId(recipient);
        if (!subjectType.empty()) audience->requiredType = kernel::StableEntityTypeId(subjectType);
        if (!subject.empty())
        {
            audience->subjectType = kernel::StableEntityTypeId(subject);
            audience->relation = kernel::StableRelationTypeId(relation);
            audience->incoming = direction == "incoming";
        }
        candidate.spec_.pendingAudience = std::move(audience);
    }
    const auto titleField = property("title_field"), descriptionField = property("description_field");
    const auto titleSuffix = property("title_suffix"), descriptionSuffix = property("description_suffix");
    candidate.spec_.dataPrefix = property("data_prefix");
    candidate.spec_.windowName = property("window");
    candidate.spec_.choiceListName = property("choice_list");
    candidate.spec_.choiceListSource = property("choice_source");
    candidate.spec_.choiceAction = property("choice_action");
    if (asset.properties.count("choice_stride") || asset.properties.count("choice_last_offset"))
    {
        const auto positive = [&](const char* name, std::int64_t& value) {
            const auto text = property(name);
            const auto end = text.data() + text.size();
            const auto result = std::from_chars(text.data(), end, value);
            return result.ec == std::errc{} && result.ptr == end && value > 0 && value <= 32767;
        };
        if (!positive("choice_stride", candidate.spec_.choiceStride)
            || (asset.properties.count("choice_last_offset") && !positive("choice_last_offset", candidate.spec_.choiceLastOffset)))
        { message = "choice offsets require a positive stride and optional positive last offset"; return false; }
    }
    if (!asset.queries.empty())
    {
        for (const auto& query : asset.queries)
            if (query.name.rfind(candidate.spec_.dataPrefix + ".context.", 0) != 0
                || query.binding.cardinality == kernel::QueryCardinality::Many)
            { message = "interaction queries must be scalar context outputs"; return false; }
        auto queries = std::make_shared<presentation_contract::PresentationAsset>(asset);
        queries->kind = "gui_query_binding";
        queries->content.clear();
        auto prepared = std::make_shared<GuiQueryPublisher>();
        if (!prepared->Bind({*queries}, catalog, message)) return false;
        candidate.spec_.contextPlan = std::move(prepared);
        candidate.spec_.contextQueries = std::move(queries);
    }
    candidate.spec_.visibilityPredicate = property("visibility_predicate");
    candidate.spec_.directSubmitWidget = property("direct_submit_widget");
    const auto direct = property("submit_without_choice");
    if (!direct.empty() && direct != "yes" && direct != "no")
    { message = "submit_without_choice must be yes or no"; return false; }
    candidate.spec_.submitWithoutChoice = direct == "yes";
    if (asset.properties.count("layout_role") || asset.properties.count("layout_binding"))
    {
        candidate.layoutRole_ = property("layout_role");
        candidate.layoutBinding_ = property("layout_binding");
        if (candidate.layoutRole_.empty() || candidate.layoutBinding_.empty() || candidate.spec_.submitWithoutChoice
            || candidate.layoutBinding_ == asset.canonicalName)
        { message = "alternate layout requires a role and a different choice binding"; return false; }
    }
    const auto inspect = property("inspect_disabled");
    if (!inspect.empty() && inspect != "yes" && inspect != "no")
    { message = "inspect_disabled must be yes or no"; return false; }
    candidate.inspectDisabled_ = inspect == "yes";
    const auto hide = property("hide_ineligible");
    if (!hide.empty() && hide != "yes" && hide != "no")
    { message = "hide_ineligible must be yes or no"; return false; }
    candidate.spec_.hideIneligible = hide == "yes";
    const auto order = property("directory_order");
    if (!order.empty() && order != "eligible_reverse_then_disabled")
    { message = "unknown interaction directory_order: " + order; return false; }
    candidate.eligibleReverseFirst_ = !order.empty();
    const auto refresh = property("directory_refresh");
    if (!refresh.empty() && refresh != "disable_only")
    { message = "unknown interaction directory refresh policy"; return false; }
    candidate.disableOnly_ = refresh == "disable_only";
    if (asset.properties.count("inspection_list") || asset.properties.count("inspection_open"))
    {
        candidate.inspectionList_ = property("inspection_list");
        candidate.inspectionOpen_ = property("inspection_open");
        if (candidate.inspectionList_.empty() || candidate.inspectionOpen_.empty()
            || candidate.inspectionList_ == candidate.listName_ || candidate.inspectionOpen_ == candidate.listName_
            || candidate.inspectionList_ == candidate.inspectionOpen_ || candidate.disableOnly_)
        { message = "Inspection requires distinct list and open keys with a live directory"; return false; }
    }
    const auto contentType = property("content_type"), identityNamespace = property("namespace");
    if (contentType.empty() || identityNamespace.empty() || candidate.listName_.empty()
        || candidate.subject_.empty() || candidate.spec_.dataPrefix.empty() || candidate.spec_.windowName.empty()
        || candidate.spec_.choiceListName.empty() || candidate.spec_.choiceListSource.empty()
        || candidate.spec_.choiceAction.empty())
    { message = "interaction binding is missing required selectors"; return false; }
    std::set<std::uint64_t> identities;
    for (const auto& document : documents)
    {
        if (!document || document->contentType != contentType || !document->structured) continue;
        for (std::size_t index = 0; index < document->interactions.size(); ++index)
        {
            const auto& interaction = document->interactions[index];
            if (interaction.layout.identityNamespace != identityNamespace) continue;
            if (!subjectType.empty() && interaction.layout.subjectEntityType != subjectType) continue;
            if (!candidate.layoutRole_.empty()
                && std::none_of(interaction.layout.contextRoles.begin(), interaction.layout.contextRoles.end(),
                    [&](const auto& role) { return role.name == candidate.layoutRole_ && role.cardinality != "many"; }))
            { message = "invalid alternate layout role: " + candidate.layoutRole_; return false; }
            const auto& audience = candidate.spec_.pendingAudience;
            if (audience && !audience->subjectRole.empty()
                && std::none_of(interaction.layout.contextRoles.begin(), interaction.layout.contextRoles.end(),
                    [&](const auto& role) {
                        return role.name == audience->subjectRole && role.cardinality != "many"
                            && kernel::StableEntityTypeId(role.entityType) == audience->subjectType;
                    }))
            { message = "invalid pending subject role: " + audience->subjectRole; return false; }
            if (audience && !audience->recipientRole.empty()
                && kernel::StableEntityTypeId(interaction.layout.subjectEntityType) == audience->subjectType
                && std::none_of(interaction.layout.contextRoles.begin(), interaction.layout.contextRoles.end(),
                    [&](const auto& role) {
                        return role.name == audience->recipientRole && role.cardinality != "many"
                            && kernel::StableEntityTypeId(role.entityType) == audience->recipientType;
                    }))
            { message = "invalid pending recipient role: " + audience->recipientRole; return false; }
            const auto id = kernel::StableContextProgramId(identityNamespace + "::" + interaction.identity).value;
            if (!interaction.unavailableReason.empty() && (interaction.identity.empty() || identities.count(id))) continue;
            if (interaction.identity.empty() || !id || !identities.insert(id).second)
            { message = "duplicate or invalid interaction identity: " + interaction.identity; return false; }
            Row row{document, index, id, {}, {}};
            if (titleField.empty()) row.titleKey = interaction.identity + titleSuffix;
            if (descriptionField.empty()) row.descriptionKey = interaction.identity + descriptionSuffix;
            if (!titleField.empty() || !descriptionField.empty())
                ProjectData(interaction.fields, interaction.layout.caseInsensitive, [&](const std::string& name, const std::string& value) {
                    if (name == titleField) row.titleKey = value;
                    if (name == descriptionField) row.descriptionKey = value;
                });
            candidate.rows_.push_back(std::move(row));
        }
    }
    if (!candidate.eligibleReverseFirst_)
        std::sort(candidate.rows_.begin(), candidate.rows_.end(), [](const Row& first, const Row& second) {
            return first.document->interactions[first.index].identity < second.document->interactions[second.index].identity;
        });
    for (std::size_t index = 0; index < candidate.rows_.size(); ++index)
        candidate.rowIndex_.emplace(candidate.rows_[index].id, index);
    *this = std::move(candidate);
    return true;
}

NativeInteractionPanelSpec NativeInteractionBinding::SpecFor(const Row& row, const Localize& localize, bool includeChoices) const
{
    auto spec = spec_;
    spec.title = localize && !row.titleKey.empty() ? localize(row.titleKey) : row.titleKey;
    spec.description = localize && !row.descriptionKey.empty() ? localize(row.descriptionKey) : row.descriptionKey;
    if (includeChoices && outline_ && localize && !spec.submitWithoutChoice)
    {
        const auto& interaction = row.document->interactions[row.index];
        for (const auto& choice : interaction.choices)
            spec.choiceText.push_back(outline_->Project(choice.fields, interaction.layout.caseInsensitive, localize, nullptr));
    }
    return spec;
}

bool NativeInteractionBinding::LinkLayout(const std::map<std::string, NativeInteractionBinding>& bindings, std::string& message)
{
    if (layoutBinding_.empty()) return true;
    alternateLayout_.reset();
    const auto found = bindings.find(layoutBinding_);
    if (found == bindings.end() || !found->second.layoutBinding_.empty())
    { message = "missing or chained alternate layout: " + layoutBinding_; return false; }
    const auto& layout = found->second.Spec();
    if (layout.submitWithoutChoice || layout.dataPrefix != spec_.dataPrefix || layout.choiceAction != spec_.choiceAction
        || layout.windowName == spec_.windowName)
    { message = "incompatible alternate choice layout: " + layoutBinding_; return false; }
    alternateLayout_ = std::make_shared<const NativeInteractionPanelSpec>(layout);
    return true;
}

bool NativeInteractionBinding::Open(std::uint64_t rowId, const Subjects& subjects, NativeInteractionPanel& panel,
    std::string& message, std::uint64_t pendingSequence, const Localize& localize) const
{
    if (pendingSequence && spec_.pendingAudience)
    { message = "opening an addressed call requires authoritative pending selection"; return false; }
    const auto found = rowIndex_.find(rowId);
    if (found == rowIndex_.end()) { message = "interaction row or declared subject is unavailable"; return false; }
    const auto& row = rows_[found->second];
    auto spec = SpecFor(row, localize);
    spec.contextCallSequence = pendingSequence;
    return OpenRow(row, subjects, panel, std::move(spec), message);
}

bool NativeInteractionBinding::OpenRow(const Row& row, const Subjects& subjects, NativeInteractionPanel& panel,
    NativeInteractionPanelSpec spec, std::string& message) const
{
    const auto subject = subjects.find(subject_);
    if (subject == subjects.end())
    { message = "interaction row or declared subject is unavailable"; return false; }
    runtime::SemanticEffectArguments arguments;
    arguments.subject = subject->second;
    const auto& interaction = row.document->interactions[row.index];
    if (!interaction.unavailableReason.empty())
    { message = interaction.unavailableReason; return false; }
    for (const auto& role : interaction.layout.contextRoles)
    {
        const auto binding = roles_.find(role.name);
        const auto value = binding == roles_.end() ? subjects.end() : subjects.find(binding->second);
        if (value == subjects.end()) arguments.roles.push_back(std::nullopt);
        else
        {
            const auto& selected = value->second;
            using Kind = kernel::AlgorithmSemanticScopeSubjectKind;
            const auto kind = selected.kind == Kind::Entity ? kernel::MechanismReferenceKind::Entity
                : selected.kind == Kind::Relation ? kernel::MechanismReferenceKind::Relation
                : selected.kind == Kind::StaticDefinition ? kernel::MechanismReferenceKind::StaticDefinition
                : selected.kind == Kind::MechanismInstance ? kernel::MechanismReferenceKind::MechanismInstance
                : kernel::MechanismReferenceKind::Custom;
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{{kind, selected.type, selected.id}});
        }
    }
    return OpenWithArguments(row, std::move(arguments), panel, std::move(spec), message);
}

bool NativeInteractionBinding::OpenWithArguments(const Row& row, runtime::SemanticEffectArguments arguments,
    NativeInteractionPanel& panel, NativeInteractionPanelSpec spec, std::string& message) const
{
    if (!layoutRole_.empty())
    {
        if (!alternateLayout_) { message = "unlinked alternate choice layout"; return false; }
        const auto& roles = row.document->interactions[row.index].layout.contextRoles;
        const auto match = std::find_if(roles.begin(), roles.end(), [&](const auto& role) { return role.name == layoutRole_; });
        const auto slot = static_cast<std::size_t>(match - roles.begin());
        if (match != roles.end() && slot < arguments.roles.size() && arguments.roles[slot] && !arguments.roles[slot]->empty())
        {
            const auto& values = *arguments.roles[slot];
            if (values.size() != 1 || values.front().kind != kernel::MechanismReferenceKind::Entity
                || values.front().type != kernel::StableEntityTypeId(match->entityType).value || !values.front().value)
            { message = "invalid alternate layout argument: " + layoutRole_; return false; }
            spec.windowName = alternateLayout_->windowName;
            spec.choiceListName = alternateLayout_->choiceListName;
            spec.choiceListSource = alternateLayout_->choiceListSource;
            spec.choiceStride = alternateLayout_->choiceStride;
            spec.choiceLastOffset = alternateLayout_->choiceLastOffset;
        }
    }
    return panel.Open(row.document, row.index, std::move(spec), std::move(arguments), message);
}

std::uint64_t NativeInteractionBinding::FindIdentity(std::string_view identity) const
{
    if (eligibleReverseFirst_)
    {
        const auto row = std::find_if(rows_.begin(), rows_.end(), [&](const Row& entry) {
            return entry.document->interactions[entry.index].identity == identity;
        });
        return row == rows_.end() ? 0 : row->id;
    }
    const auto row = std::lower_bound(rows_.begin(), rows_.end(), identity, [](const Row& entry, std::string_view key) {
        return entry.document->interactions[entry.index].identity < key;
    });
    return row != rows_.end() && row->document->interactions[row->index].identity == identity ? row->id : 0;
}

bool NativeInteractionBinding::Contains(std::uint64_t id) const
{
    return rowIndex_.count(id) != 0;
}

NativeInteractionBinding::Subjects NativeInteractionBinding::SelectSubjects(const Subjects& available,
    const std::string& subjectAlias) const
{
    Subjects selected;
    const auto copy = [&](const std::string& source, const std::string& target) {
        const auto found = available.find(source);
        if (found != available.end()) selected.emplace(target, found->second);
    };
    copy(subjectAlias.empty() ? subject_ : subjectAlias, subject_);
    for (const auto& role : roles_)
        if (role.second != subject_) copy(role.second, role.second);
    return selected;
}

bool NativeInteractionBinding::AcceptsPending(const runtime::PendingContextCall& call,
    const runtime::KernelRuntime& runtime) const
{
    return call.sequence && call.dueTick <= runtime.Query().Tick() && Contains(call.program.value)
        && (!spec_.pendingAudience || spec_.pendingAudience->Allows(call, runtime));
}

bool NativeInteractionBinding::OpenPending(const runtime::PendingContextCall& call,
    const runtime::KernelRuntime& runtime, NativeInteractionPanel& panel,
    const Localize& localize, std::string& message) const
{
    runtime::PendingContextCall current;
    if (!runtime.FindContextCall(call.sequence, current) || current.program != call.program
        || !AcceptsPending(current, runtime))
    { message = "pending call does not belong to this interaction binding"; return false; }
    const auto& row = rows_[rowIndex_.at(current.program.value)];
    auto spec = SpecFor(row, localize);
    spec.contextCallSequence = current.sequence;
    return OpenWithArguments(row, std::move(current.arguments), panel, std::move(spec), message);
}

bool NativeInteractionBinding::CanSubmit(const presentation::gui::GuiListItem& item) const
{
    const auto flag = [&](const char* name) {
        const auto* value = std::get_if<bool>(item.Find(name));
        return value && *value;
    };
    return flag("visible") && flag("enabled") && (!inspectDisabled_ || flag("eligible"));
}

bool NativeInteractionBinding::Publish(const runtime::KernelRuntime& runtime, const Subjects& subjects,
    presentation::gui::GuiDataRegistry& data, const kernel::AlgorithmExecutionPolicy& policy,
    const Localize& localize, std::string& message, bool sameOpenDirectory) const
{
    const auto* previous = data.FindList(listName_);
    if (disableOnly_ && sameOpenDirectory && previous)
    {
        if (previous->items.size() > policy.instructionBudget)
        { data.RemoveList(listName_); message = "interaction refresh exceeded its row budget"; return false; }
        auto retained = *previous;
        for (auto& item : retained.items)
        {
            if (!CanSubmit(item)) continue;
            NativeInteractionPanel panel;
            std::string issue;
            if (!Open(item.id, subjects, panel, issue))
            { data.RemoveList(listName_); message = std::move(issue); return false; }
            if (panel.Refresh(runtime, policy)) continue;
            item.fields[inspectDisabled_ ? "eligible" : "enabled"] = false;
            item.fields["blocked"] = true;
            if (panel.Eligibility().outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch)
                item.fields["projected.eligibility"] = std::int64_t{0};
            else item.fields.erase("projected.eligibility");
            item.fields["reason"] = panel.Message();
        }
        if (retained.items != previous->items)
        {
            ++retained.revision;
            data.SetList(listName_, std::move(retained));
        }
        message.clear();
        return true;
    }
    presentation::gui::GuiListModel model;
    std::vector<presentation::gui::GuiListItem> disabled;
    std::size_t visited = 0;
    for (const auto& row : rows_)
    {
        if (visited++ >= policy.instructionBudget)
        { data.RemoveList(listName_); message = "interaction publication exceeded its row budget"; return false; }
        NativeInteractionPanel panel;
        std::string issue;
        const auto& interaction = row.document->interactions[row.index];
        auto spec = SpecFor(row, localize, false);
        presentation::gui::GuiListItem item;
        item.id = row.id;
        item.text = spec.title;
        item.fields["identity"] = interaction.identity;
        item.fields["title"] = item.text;
        item.fields["description"] = spec.description;
        const bool opened = OpenRow(row, subjects, panel, std::move(spec), issue);
        const bool enabled = opened && panel.Refresh(runtime, policy);
        const bool visible = opened && panel.Data().ResolveBool(spec_.dataPrefix + ".visible");
        if (!visible && eligibleReverseFirst_) continue;
        if (visible && spec_.rowFields && spec_.submitWithoutChoice)
            spec_.rowFields->Publish(interaction.entry, interaction.layout.caseInsensitive, item);
        if (visible && spec_.contextQueries && spec_.submitWithoutChoice)
            for (const auto& query : spec_.contextQueries->queries)
                if (panel.Data().ResolveBool(query.name + ".available"))
                    if (const auto* value = panel.Data().Find(query.name)) item.fields[query.name] = *value;
        if (visible && outline_ && spec_.submitWithoutChoice)
            for (const auto& field : outline_->Project(interaction.fields, interaction.layout.caseInsensitive, localize, &data))
                item.fields[field.first] = field.second;
        item.fields["visible"] = visible;
        item.fields["enabled"] = enabled || (inspectDisabled_ && visible);
        if (inspectDisabled_) item.fields["eligible"] = enabled;
        item.fields["blocked"] = visible && !enabled;
        if (visible && (enabled || panel.Eligibility().outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch))
            item.fields["projected.eligibility"] = std::int64_t{enabled};
        item.fields["reason"] = opened ? panel.Message() : issue;
        item.fields["source"] = std::string(row.document->source->VirtualPath()) + ":"
            + std::to_string(interaction.entry ? interaction.entry->span.begin.line : 0);
        if (eligibleReverseFirst_ && !enabled) disabled.push_back(std::move(item));
        else model.items.push_back(std::move(item));
    }
    if (eligibleReverseFirst_)
    {
        std::reverse(model.items.begin(), model.items.end());
        model.items.insert(model.items.end(), std::make_move_iterator(disabled.begin()),
            std::make_move_iterator(disabled.end()));
    }
    model.revision = previous ? previous->revision + (model.items != previous->items ? 1 : 0) : 1;
    data.SetList(listName_, std::move(model));
    if (!inspectionList_.empty() && data.ResolveBool(inspectionOpen_))
    {
        const auto* inspection = data.FindList(inspectionList_);
        const auto* inspected = inspection && inspection->size() == 1
            ? data.FindStableListItem(listName_, inspection->items.front().id) : nullptr;
        const auto* visible = inspected ? std::get_if<bool>(inspected->Find("visible")) : nullptr;
        if (!visible || !*visible)
        {
            data.RemoveList(inspectionList_);
            data.Set(inspectionOpen_, false);
        }
    }
    message.clear();
    return true;
}

}
