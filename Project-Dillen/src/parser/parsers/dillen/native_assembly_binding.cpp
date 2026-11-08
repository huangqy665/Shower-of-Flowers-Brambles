#include "native_assembly_binding.hpp"

#include <algorithm>
#include <set>
#include <utility>

#include "file_catalog.hpp"
#include "token.hpp"

namespace dillen::authoring {
namespace {

std::string Text(const syntax::Token& token)
{
    return token.kind == syntax::TokenKind::QuotedString
        ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
}

bool FileIdentity(const parser::NativeAssemblyLayout& layout, const syntax::Entry& entry,
    std::string& output, parser::DiagnosticBag& diagnostics)
{
    if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
        || !entry.value || entry.value->kind != syntax::NodeKind::Scalar)
    {
        diagnostics.Error("native_assembly.invalid_selector", "assembly selector requires an assigned relative file name", parser::ConvertSyntaxSpan(entry.span));
        return false;
    }
    const auto path = parser::FileCatalog::NormalizeVirtualPath(Text(entry.value->scalar));
    const auto directory = parser::FileCatalog::NormalizeVirtualPath(layout.directory);
    const auto safe = [](const std::string& value)
    {
        if (value.empty() || value.front() == '/' || value.find(':') != std::string::npos) return false;
        std::size_t start = 0;
        while (start < value.size())
        {
            const auto end = value.find('/', start);
            const auto part = value.substr(start, end == std::string::npos ? end : end - start);
            if (part.empty() || part == "." || part == "..") return false;
            if (end == std::string::npos) break;
            start = end + 1;
        }
        return value.back() != '/';
    };
    if (!safe(path) || !safe(directory))
    {
        diagnostics.Error("native_assembly.invalid_path", "assembly references must remain inside their declared source directory", parser::ConvertSyntaxSpan(entry.span));
        return false;
    }
    output = directory + "/" + path;
    return true;
}

std::string EncodeIdentity(const std::string& value)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (const unsigned char character : value)
    {
        result.push_back(digits[character >> 4]);
        result.push_back(digits[character & 15]);
    }
    return result;
}

bool IsNode(const parser::NativeAssemblyLayout& layout, const syntax::Entry& entry)
{
    return entry.key && std::find(layout.nodes.begin(), layout.nodes.end(), Text(*entry.key)) != layout.nodes.end();
}

}

bool DeclareNativeAssemblies(
    const std::vector<NativeAssemblySource>& sources,
    const std::vector<NativeAssemblyDeclaration>& declarations,
    const kernel::ComponentSchemaRegistry& schemas,
    kernel::EntityDefinitionRegistry& entities,
    std::vector<NativeAssemblySelection>& output,
    parser::DiagnosticBag& diagnostics
)
{
    output.clear();
    using Group = std::pair<std::string, std::string>;
    std::set<Group> groups;
    for (const auto& declaration : declarations)
    {
        const auto& layout = declaration.layout;
        if (!groups.emplace(declaration.sourceLayer, declaration.bindingName).second)
        {
            diagnostics.Error("native_assembly.duplicate_layout", "assembly binding is declared twice", layout.declarationSpan);
            return false;
        }
        std::map<std::string, std::shared_ptr<const parser::NativeSourceDocument>> files;
        for (const auto& source : sources)
            if (source.document && source.sourceLayer == declaration.sourceLayer && source.document->bindingName == declaration.bindingName
                && !files.emplace(parser::FileCatalog::NormalizeVirtualPath(source.document->source.VirtualPath()), source.document).second)
            {
                diagnostics.Error("native_assembly.duplicate_file", "assembly file identity is ambiguous", layout.declarationSpan);
                return false;
            }
        for (const auto& source : sources)
        {
            if (!source.document || source.sourceLayer != declaration.sourceLayer
                || source.document->bindingName != layout.selectorBinding || !source.document->state) continue;
            NativeAssemblySelection selection{source.document, layout, {}};
            for (const auto& item : source.document->state->entries)
            {
                if (!item.entry || !item.entry->key || Text(*item.entry->key) != layout.selectorField) continue;
                std::string file;
                if (!FileIdentity(layout, *item.entry, file, diagnostics)) return false;
                if (selection.candidates.count(file)) continue;
                const auto found = files.find(file);
                if (found == files.end()) continue;
                NativeAssemblyCandidate candidate{found->second, {}};
                if (candidate.document->structured)
                {
                    auto subject = source.document->state->subjectKey;
                    if (source.document->state->layout.identityCaseInsensitive)
                        for (auto& character : subject)
                            if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
                    const auto prefix = layout.namePrefix + EncodeIdentity(subject) + "." + EncodeIdentity(file);
                    const auto append = [&](const auto& recurse, const syntax::Node& node, const std::string& ordinal,
                        const std::string& kind, kernel::EntityDefinitionId parent, std::size_t depth) -> bool
                    {
                        const auto span = parser::ConvertSyntaxSpan(node.span);
                        if (depth > 128)
                        {
                            diagnostics.Error("native_assembly.depth_limit", "assembly hierarchy exceeds 128 levels", span);
                            return false;
                        }
                        kernel::EntityDefinition entity;
                        entity.type = kernel::StableEntityTypeId(layout.state.subjectEntityType);
                        entity.canonicalName = prefix + "." + ordinal;
                        entity.id = kernel::StableEntityDefinitionId(entity.type, entity.canonicalName);
                        entity.instantiateInitially = false;
                        entity.source = {source.sourceLayer, std::string(candidate.document->source.VirtualPath()), span.begin.line, span.begin.column};
                        for (const auto& declared : layout.components)
                        {
                            kernel::EntityComponentDefinition component;
                            component.type = kernel::StableComponentTypeId(declared.first);
                            component.schemaVersion = declared.second;
                            if (declared.first == layout.state.identityComponent)
                            {
                                component.fields.emplace(layout.state.identityField, kernel::MechanismValue(entity.canonicalName));
                                component.fields.emplace(layout.kindField, kernel::MechanismValue(kind));
                            }
                            entity.components.push_back(std::move(component));
                        }
                        const auto identity = entity.canonicalName;
                        const auto definition = entity.id;
                        if (entities.Declare(std::move(entity), schemas) != kernel::EntityDefinitionDeclareResult::Added)
                        {
                            diagnostics.Error("native_assembly.entity_rejected", "assembly instance identity or Component declaration is invalid or duplicated", span);
                            return false;
                        }
                        candidate.nodes.push_back({definition, parent, identity, &node});
                        std::size_t child = 0;
                        for (const auto& entry : node.entries)
                        {
                            if (!IsNode(layout, entry)) continue;
                            if (!entry.relation || *entry.relation != syntax::RelationOperator::Assign
                                || !entry.value || entry.value->kind != syntax::NodeKind::Block)
                            {
                                diagnostics.Error("native_assembly.invalid_node", "declared hierarchy node must be an assigned block", parser::ConvertSyntaxSpan(entry.span));
                                return false;
                            }
                            if (!recurse(recurse, *entry.value, ordinal + "." + std::to_string(child++),
                                    Text(*entry.key), definition, depth + 1)) return false;
                        }
                        return true;
                    };
                    if (!append(append, candidate.document->syntax.root, "0", layout.rootKind, {}, 0)) return false;
                }
                selection.candidates.emplace(file, std::move(candidate));
            }
            output.push_back(std::move(selection));
        }
    }
    return true;
}

bool AppendNativeAssemblyWrites(
    const std::vector<NativeAssemblySelection>& selections,
    const kernel::FrozenRuntimeCatalog& catalog,
    parser::NativeStateDate asOf,
    std::vector<BoundNativeStateWrite>& output,
    parser::DiagnosticBag& diagnostics
)
{
    auto staged = output;
    std::vector<BoundNativeStateWrite> creates;
    std::vector<BoundNativeStateWrite> relations;
    std::vector<parser::NativeStateTimeline> timelines;
    std::vector<const parser::NativeSourceDocument*> documents;
    std::set<std::pair<kernel::EntityDefinitionId, std::string>> subjects;
    bool success = true;
    std::size_t selectedCount = 0;
    std::size_t missingCount = 0;
    std::size_t invalidCount = 0;
    for (const auto& selection : selections)
    {
        if (!selection.selector || !selection.selector->state) return false;
        const auto entries = parser::SelectNativeStateEntries(*selection.selector->state, asOf);
        if (!entries) return false;
        const syntax::Entry* selected = nullptr;
        const auto choose = [&](const auto& items)
        {
            for (const auto* item : items)
                if (item->entry && item->entry->key && Text(*item->entry->key) == selection.layout.selectorField) selected = item->entry;
        };
        choose(entries->undated);
        choose(entries->dated);
        if (!selected) continue;
        ++selectedCount;
        const auto span = parser::ConvertSyntaxSpan(selected->span);
        std::string file;
        if (!FileIdentity(selection.layout, *selected, file, diagnostics)) return false;
        const auto found = selection.candidates.find(file);
        BoundNativeStateSubject subject;
        if (!BindNativeStateSubject(*selection.selector, catalog, subject, diagnostics)) return false;
        if (!subjects.emplace(subject.entityDefinition, selection.layout.selectorField).second)
        {
            diagnostics.Error("native_assembly.selector_conflict", "multiple histories select the same subject assembly", span);
            return false;
        }
        const auto recordStatus = [&](const std::string& status, const std::string& reason) -> bool
        {
            const auto& selectorLayout = selection.selector->state->layout;
            if (selectorLayout.provenanceComponent.empty() && !selection.layout.reportUnavailableSource) return true;
            const auto component = kernel::StableComponentTypeId(selectorLayout.provenanceComponent);
            const auto* componentLayout = catalog.FindComponentLayout(component);
            if (componentLayout)
            {
                const auto slot = componentLayout->fieldSlotsByName.find(selectorLayout.provenanceField);
                if (slot != componentLayout->fieldSlotsByName.end())
                    for (auto& write : staged)
                    {
                        auto* command = std::get_if<kernel::ComponentSetFieldCommand>(&write.command.payload);
                        if (!command || command->owner != kernel::StableEntityId(subject.entityDefinition)
                            || command->component != component || command->field != slot->second) continue;
                        using Value = kernel::MechanismValue;
                        auto* metadata = std::get_if<Value::Object>(&command->value.data);
                        if (!metadata) break;
                        const auto fields = metadata->find("fields");
                        auto* origins = fields == metadata->end() ? nullptr : std::get_if<Value::Object>(&fields->second.data);
                        if (!origins) break;
                        const auto origin = origins->find(selection.layout.selectorField);
                        auto* record = origin == origins->end() ? nullptr : std::get_if<Value::Object>(&origin->second.data);
                        if (!record) break;
                        (*record)["status"] = Value(status);
                        (*record)["identity"] = Value(file);
                        (*record)["assembly_status"] = Value(reason);
                        if (status == "assembled")
                        {
                            (*record)["node_count"] = Value(static_cast<std::int64_t>(found->second.nodes.size()));
                            (*record)["root"] = Value(kernel::MechanismReference{
                                kernel::MechanismReferenceKind::Entity,
                                kernel::StableEntityTypeId(selection.layout.state.subjectEntityType).value,
                                kernel::StableEntityId(found->second.nodes.front().definition).value});
                        }
                        return true;
                    }
            }
            diagnostics.Error("native_assembly.provenance_missing", "assembly reporting requires explicit selector provenance in the same initialization transaction", span);
            return false;
        };
        if (found == selection.candidates.end() || !found->second.document->structured || found->second.nodes.empty())
        {
            const bool missing = found == selection.candidates.end();
            if (missing) ++missingCount;
            else ++invalidCount;
            const auto message = std::string(missing ? "selected assembly file is missing: " : "selected assembly file is structurally invalid: ") + file;
            if (selection.layout.reportUnavailableSource)
            {
                if (!recordStatus("unresolved", missing ? "missing_source" : "invalid_source")) return false;
                diagnostics.Warning("native_assembly.source_unavailable", message, span);
            }
            else
            {
                diagnostics.Error("native_assembly.source_unavailable", message, span);
                success = false;
            }
            continue;
        }
        if (!recordStatus("assembled", "complete_source")) return false;
        const auto subjectType = catalog.FindEntityDefinition(subject.entityDefinition)->type;
        const auto nodeType = kernel::StableEntityTypeId(selection.layout.state.subjectEntityType);
        const auto parentType = kernel::StableRelationTypeId(selection.layout.parentRelation);
        const auto ownerType = kernel::StableRelationTypeId(selection.layout.subjectRelation);
        const auto matches = [&](kernel::RelationTypeId type, kernel::EntityTypeId source, kernel::EntityTypeId target)
        {
            const auto* relation = catalog.FindRelationLayout(type);
            return relation && (!relation->sourceType || *relation->sourceType == source)
                && (!relation->targetType || *relation->targetType == target);
        };
        if (!matches(parentType, nodeType, nodeType) || !matches(ownerType, subjectType, nodeType))
        {
            diagnostics.Error("native_assembly.relation_type_mismatch", "assembly parent or subject relation has no matching selected Schema", span);
            return false;
        }
        for (const auto& node : found->second.nodes)
        {
            const auto* definition = catalog.FindEntityDefinition(node.definition);
            const auto nodeSpan = parser::ConvertSyntaxSpan(node.source->span);
            if (!definition || definition->instantiateInitially || definition->type != nodeType)
            {
                diagnostics.Error("native_assembly.definition_missing", "assembly requires selected deferred Entity Definitions", nodeSpan);
                return false;
            }
            creates.push_back({kernel::WorldCommand::CreateEntity(node.definition), nodeSpan});
            const auto entity = kernel::StableEntityId(node.definition);
            relations.push_back({kernel::WorldCommand::AddRelation(ownerType, kernel::StableEntityId(subject.entityDefinition), entity), span});
            if (node.parent)
                relations.push_back({kernel::WorldCommand::AddRelation(parentType, entity, kernel::StableEntityId(node.parent)), nodeSpan});
            parser::NativeStateTimeline timeline{node.identity, selection.layout.state, {}};
            for (const auto& entry : node.source->entries)
                if (!IsNode(selection.layout, entry)) timeline.entries.push_back({&entry, std::nullopt});
            timelines.push_back(std::move(timeline));
            documents.push_back(found->second.document.get());
        }
    }
    std::vector<NativeStateInput> inputs;
    if (selectedCount)
        diagnostics.Note("native_assembly.selection_summary", "selected=" + std::to_string(selectedCount)
            + " missing=" + std::to_string(missingCount) + " invalid=" + std::to_string(invalidCount)
            + " planned_nodes=" + std::to_string(timelines.size()));
    for (std::size_t index = 0; index < timelines.size(); ++index) inputs.push_back({documents[index], &timelines[index]});
    std::vector<BoundNativeStateWrite> writes;
    if (!BindNativeStateInputs(inputs, catalog, asOf, writes, diagnostics) || !success) return false;
    for (auto& write : staged) creates.push_back(std::move(write));
    for (auto& write : writes) creates.push_back(std::move(write));
    for (auto& relation : relations) creates.push_back(std::move(relation));
    output = std::move(creates);
    return true;
}

}
