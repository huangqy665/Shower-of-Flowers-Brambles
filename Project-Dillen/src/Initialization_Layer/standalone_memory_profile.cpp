#include "standalone_memory_profile.hpp"

#include <map>
#include <set>

#include "runtime_catalog_memory.hpp"
#include "world_memory.hpp"

namespace dillen::host {

namespace {

std::size_t StringStorage(const std::string& value)
{
    const auto address = reinterpret_cast<std::uintptr_t>(value.data());
    const auto object = reinterpret_cast<std::uintptr_t>(&value);
    return address >= object && address < object + sizeof(value) ? 0 : value.capacity() + 1;
}

struct SourceMemory
{
    std::size_t documents = 0;
    std::size_t sourceBytes = 0;
    std::size_t nodes = 0;
    std::size_t syntaxBytes = 0;
    std::size_t tokens = 0;
    std::size_t tokenBytes = 0;
    std::size_t stateLayouts = 0;
    std::size_t stateLayoutBytes = 0;
    std::size_t stateEntries = 0;
    std::size_t stateEntryBytes = 0;
};

void CountSyntax(const syntax::Node& node, SourceMemory& memory)
{
    ++memory.nodes;
    memory.syntaxBytes += node.entries.capacity() * sizeof(syntax::Entry);
    for (const auto& entry : node.entries)
    {
        if (!entry.value) continue;
        memory.syntaxBytes += sizeof(syntax::Node);
        CountSyntax(*entry.value, memory);
    }
}

void CountStateLayout(const parser::NativeStateLayout& layout, SourceMemory& memory)
{
    ++memory.stateLayouts;
    memory.stateLayoutBytes += layout.fields.capacity() * sizeof(parser::NativeStateLayout::Field)
        + layout.relations.capacity() * sizeof(parser::NativeStateLayout::Relation);
    for (const auto* value : {&layout.subjectEntityType, &layout.identityComponent, &layout.identityField,
        &layout.identitySourceField, &layout.relationBaseline, &layout.provenanceComponent,
        &layout.provenanceField, &layout.itemPath, &layout.timelineField,
        &layout.recordDefinitionType, &layout.recordDefinitionPrefix})
        memory.stateLayoutBytes += StringStorage(*value);
    for (const auto& field : layout.fields)
    {
        for (const auto* value : {&field.sourceName, &field.componentName, &field.targetName,
            &field.member, &field.memberKind, &field.operation, &field.referenceKind,
            &field.referenceType, &field.referencePrefix, &field.identityComponent, &field.identityField})
            memory.stateLayoutBytes += StringStorage(*value);
        if (field.memberValue) memory.stateLayoutBytes += StringStorage(*field.memberValue);
    }
    for (const auto& relation : layout.relations)
        for (const auto* value : {&relation.sourceName, &relation.relationName, &relation.direction,
            &relation.operation, &relation.entityType, &relation.identityComponent, &relation.identityField,
            &relation.transitionComponent, &relation.transitionField, &relation.setBefore})
            memory.stateLayoutBytes += StringStorage(*value);
}

void CountTimeline(const parser::NativeStateTimeline& timeline, SourceMemory& memory,
    std::set<const parser::NativeStateLayout*>& layouts)
{
    if (timeline.layout && layouts.insert(timeline.layout.get()).second)
        CountStateLayout(*timeline.layout, memory);
    memory.stateEntries += timeline.entries.size();
    memory.stateEntryBytes += timeline.entries.capacity() * sizeof(parser::NativeStateEntry)
        + StringStorage(timeline.subjectKey);
}

void Emit(const std::string& owner, const SourceMemory& memory, const StandaloneMemoryProfileSink& sink)
{
    sink("owner=" + owner + " documents=" + std::to_string(memory.documents)
        + " source_logical_bytes=" + std::to_string(memory.sourceBytes)
        + " syntax_nodes=" + std::to_string(memory.nodes)
        + " syntax_capacity_bytes=" + std::to_string(memory.syntaxBytes)
        + " tokens=" + std::to_string(memory.tokens)
        + " token_capacity_bytes=" + std::to_string(memory.tokenBytes)
        + " state_layouts=" + std::to_string(memory.stateLayouts)
        + " state_layout_capacity_bytes=" + std::to_string(memory.stateLayoutBytes)
        + " state_entries=" + std::to_string(memory.stateEntries)
        + " state_entry_capacity_bytes=" + std::to_string(memory.stateEntryBytes));
}

}

void ProfileCatalogMemory(const kernel::FrozenRuntimeCatalog& catalog,
    const kernel::StaticDefinitionRegistry& staticDefinitions,
    const StandaloneMemoryProfileSink& sink)
{
    if (!sink) return;
    const auto report = kernel::InspectRuntimeCatalogMemory(catalog);
    for (const auto& section : report.sections)
        sink("owner=catalog." + section.name + " records=" + std::to_string(section.records)
            + " payload_bytes=" + std::to_string(section.knownPayloadBytes)
            + " capacity_bytes=" + std::to_string(section.knownCapacityBytes)
            + " values=" + std::to_string(section.valueNodes)
            + " objects=" + std::to_string(section.objectCount)
            + " lists=" + std::to_string(section.listCount)
            + " map_nodes=" + std::to_string(section.mapNodes)
            + " empty_maps=" + std::to_string(section.emptyMaps)
            + " expressions=" + std::to_string(section.expressionNodes)
            + " effects=" + std::to_string(section.effectNodes)
            + " shared_unique=" + std::to_string(section.uniqueSharedObjects)
            + " shared_references=" + std::to_string(section.sharedReferences)
            + " uninspected_containers=" + std::to_string(section.uninspectedContainers));
    sink("owner=catalog.total payload_bytes=" + std::to_string(report.knownPayloadBytes)
        + " capacity_bytes=" + std::to_string(report.knownCapacityBytes));
    for (const auto& component : report.entityComponents)
        sink("detail=catalog.entity_component type=" + catalog.Describe(kernel::ComponentTypeId{component.component})
            + " schema=" + std::to_string(component.schemaVersion)
            + " records=" + std::to_string(component.storage.records)
            + " value_slots=" + std::to_string(component.initialValueSlots)
            + " capacity_bytes=" + std::to_string(component.storage.knownCapacityBytes)
            + " map_nodes=" + std::to_string(component.storage.mapNodes)
            + " empty_maps=" + std::to_string(component.storage.emptyMaps)
            + " included_in=catalog.entity_definitions");
    const auto& definitions = staticDefinitions.All();
    std::uint64_t bytes = definitions.capacity() * sizeof(kernel::StaticDefinition);
    std::uint64_t values = 0;
    for (const auto& definition : definitions)
    {
        bytes += StringStorage(definition.canonicalName) + StringStorage(definition.source.sourceName)
            + StringStorage(definition.source.virtualPath);
        for (const auto& field : definition.fields)
        {
            const auto memory = kernel::InspectMechanismValueMemory(field.second);
            bytes += sizeof(field) - sizeof(field.second) + StringStorage(field.first) + memory.knownCapacityBytes;
            values += memory.valueNodes;
        }
    }
    sink("owner=static_registry records=" + std::to_string(definitions.size())
        + " values=" + std::to_string(values) + " capacity_bytes=" + std::to_string(bytes));
}

void ProfileWorldMemory(const world::AuthoritativeWorld& world,
    const kernel::FrozenRuntimeCatalog& catalog, const std::string& phase,
    const StandaloneMemoryProfileSink& sink)
{
    if (!sink) return;
    const auto report = world::MeasureWorldMemory(world);
    const auto emit = [&](const char* name, const world::WorldMemorySection& section) {
        const auto bytes = section.EstimatedBytes();
        sink("owner=world." + std::string(name) + " phase=" + phase
            + " records=" + std::to_string(section.records)
            + " index_records=" + std::to_string(section.indexRecords)
            + " values=" + std::to_string(section.valueCount)
            + " logical_value_slots=" + std::to_string(section.logicalValueSlots)
            + " unique_value_storages=" + std::to_string(section.uniqueValueStorages)
            + " repeated_value_storages=" + std::to_string(section.repeatedValueStorageReferences)
            + " list_elements=" + std::to_string(section.listElements)
            + " object_members=" + std::to_string(section.objectMembers)
            + " maps=" + std::to_string(section.standardMapCount)
            + " empty_maps=" + std::to_string(section.emptyStandardMaps)
            + " heap_strings=" + std::to_string(section.heapStrings)
            + " map_overhead_estimate_bytes=" + std::to_string(section.standardMapOverheadEstimateBytes.Total())
            + " exclusive_bytes=" + std::to_string(bytes.exclusive)
            + " shared_bytes=" + std::to_string(bytes.shared));
    };
    emit("entities", report.entities);
    emit("components", report.components);
    emit("relations", report.relations);
    emit("mechanisms", report.mechanisms);
    emit("scheduled_events", report.algorithmEvents);
    emit("rng", report.rngStreams);
    sink("owner=world.total phase=" + phase + " capacity_bytes=" + std::to_string(report.TotalEstimatedBytes()));
    const auto components = world::MeasureWorldComponentMemory(world.Components());
    for (const auto& component : components.types)
        sink("detail=world.component type=" + catalog.Describe(component.type) + " phase=" + phase
            + " records=" + std::to_string(component.memory.records)
            + " capacity_bytes=" + std::to_string(component.memory.EstimatedBytes().Total())
            + " map_overhead_estimate_bytes=" + std::to_string(component.memory.standardMapOverheadEstimateBytes.Total())
            + " objects=" + std::to_string(component.memory.valueKinds[static_cast<std::size_t>(kernel::MechanismValueKind::Object)])
            + " empty_maps=" + std::to_string(component.memory.emptyStandardMaps)
            + " included_in=world.components");
}

void ProfileNativeSourceMemory(
    const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>& documents,
    const source::SourceMap& sourceMap,
    const StandaloneMemoryProfileSink& sink)
{
    if (!sink) return;
    std::map<std::string, SourceMemory> groups;
    std::set<const parser::NativeOperatorTable*> operators;
    std::set<const parser::NativeOperatorLibraries*> libraries;
    std::set<const parser::NativeLayoutSyntax*> layouts;
    std::set<const parser::NativeStateLayout*> stateLayouts;
    const auto countOperator = [&](const auto& self, const parser::NativeOperatorDeclaration& declaration) -> void {
        if (declaration.syntaxOwner && layouts.insert(declaration.syntaxOwner.get()).second)
        {
            auto& memory = groups["shared_operator_syntax"];
            ++memory.documents;
            memory.sourceBytes += declaration.syntaxOwner->source->Bytes().size();
            CountSyntax(declaration.syntaxOwner->document.root, memory);
            memory.tokens += declaration.syntaxOwner->document.tokens.size();
            memory.tokenBytes += declaration.syntaxOwner->document.tokens.capacity() * sizeof(syntax::Token);
        }
        if (declaration.effectLibraries && libraries.insert(declaration.effectLibraries.get()).second)
            for (const auto& library : declaration.effectLibraries->declarations)
                for (const auto& nested : library.second) self(self, nested);
    };
    for (const auto& document : documents)
    {
        if (!document) continue;
        auto& memory = groups[document->bindingName];
        ++memory.documents;
        memory.sourceBytes += document->source->Bytes().size() + document->decodedBytes.size();
        for (const auto& text : document->delimitedStorage) memory.sourceBytes += text.size();
        CountSyntax(document->syntax.root, memory);
        memory.tokens += document->syntax.tokens.size();
        memory.tokenBytes += document->syntax.tokens.capacity() * sizeof(syntax::Token);
        if (document->stateLayout && stateLayouts.insert(document->stateLayout.get()).second)
            CountStateLayout(*document->stateLayout, memory);
        if (document->state) CountTimeline(*document->state, memory, stateLayouts);
        if (document->assemblyLayout) CountStateLayout(document->assemblyLayout->state, memory);
        for (const auto& timeline : document->stateRecords) CountTimeline(timeline, memory, stateLayouts);
        if (document->operatorTable && operators.insert(document->operatorTable.get()).second)
            for (const auto& declaration : *document->operatorTable) countOperator(countOperator, declaration);
    }
    for (const auto& group : groups) Emit(group.first, group.second, sink);
    std::size_t sourceMapBytes = sourceMap.Documents().capacity() * sizeof(source::SourceDocumentIdentity)
        + sourceMap.Entries().capacity() * sizeof(source::SourceMapEntry);
    for (const auto& document : sourceMap.Documents())
        sourceMapBytes += StringStorage(document.canonicalPath) + StringStorage(document.revision)
            + StringStorage(document.contentDigest);
    for (const auto& entry : sourceMap.Entries())
    {
        sourceMapBytes += entry.origins.capacity() * sizeof(source::SourceMapOrigin)
            + StringStorage(entry.transform.canonicalName) + StringStorage(entry.transform.implementationDigest);
        for (const auto& origin : entry.origins) sourceMapBytes += StringStorage(origin.role);
    }
    sink("owner=source_map documents=" + std::to_string(sourceMap.Documents().size())
        + " entries=" + std::to_string(sourceMap.Entries().size())
        + " capacity_bytes=" + std::to_string(sourceMapBytes));
}

}
