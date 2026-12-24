#include "catalog_archive.hpp"
#include "prepared_lua.hpp"

namespace dillen::kernel {

struct InitializationAccess
{
    static void Scripts(authoring::AuthoringRuntimeData& content, std::size_t workers)
    {
        content.catalog.scripts_ = runtime::PrepareLua(content.luaModules, content.catalog.requiredScriptEntries_,
            content.catalog.usesScriptMap_ ? workers : 1);
    }

    static void Catalog(initialization::Archive& archive, FrozenRuntimeCatalog& catalog)
    {
        auto& packages = catalog.packageLock_;
        auto& sources = catalog.sourceLock_;
        archive(catalog.ruleset_, catalog.rulesetVersion_, catalog.rulesetExtensions_, catalog.fingerprint_,
            packages.entries_, packages.resolved_, sources.entries_, sources.sourceMapDigest_, sources.resolved_,
            catalog.sourceMap_, catalog.symbols_, catalog.layouts_, catalog.definitions_, catalog.componentLayouts_,
            catalog.entityDefinitions_, catalog.relationLayouts_, catalog.relationDefinitions_, catalog.spawnDefinitions_,
            catalog.algorithms_, catalog.contextPrograms_, catalog.contextIdentities_, catalog.requiredScriptEntries_,
            catalog.usesScriptMap_,
            catalog.algorithmPrograms_, catalog.controlledScriptPrograms_,
            catalog.capabilities_, catalog.algorithmCapabilityBindings_, catalog.staticDefinitionLayouts_,
            catalog.staticDefinitions_, catalog.frozen_);
        if (!catalog.frozen_ || !catalog.fingerprint_) throw std::runtime_error("Incomplete frozen catalog");
        if (archive.Reading())
        {
            packages.RebuildIndex();
            archive.OnComplete([&catalog] { catalog.RebuildIndexes(); });
        }
    }

    static void Definitions(initialization::Archive& archive, StaticDefinitionRegistry& registry)
    {
        archive(registry.definitions_, registry.frozen_);
        if (archive.Reading()) registry.RebuildIndex();
    }
};

}

namespace dillen::initialization {

void Transfer(Archive& archive, kernel::FrozenRuntimeCatalog& catalog)
{
    kernel::InitializationAccess::Catalog(archive, catalog);
}

void Transfer(Archive& archive, kernel::StaticDefinitionRegistry& registry)
{
    kernel::InitializationAccess::Definitions(archive, registry);
}

void Transfer(Archive& archive, kernel::StaticDefinitionValueSchema& value)
{
    archive(value.kind, value.minimumNumber, value.maximumNumber, value.minimumSize, value.maximumSize,
        value.allowedValues, value.referenceType);
    archive.Deferred(value.listElement);
    archive.Deferred(value.objectFields);
}

void Transfer(Archive& archive, source::SourceMap& mapping)
{
    if (!archive.Reading()) return archive(mapping.Documents(), mapping.Entries());
    const auto count = archive.Count(0);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        source::SourceDocumentIdentity document;
        archive(document);
        if (mapping.RegisterDocument(std::move(document)) != source::SourceDocumentRegisterResult::Added)
            throw std::runtime_error("Invalid source identity in initialization data");
    }
    const auto entries = archive.Count(0);
    for (std::uint32_t index = 0; index < entries; ++index)
    {
        source::SourceMapEntry entry;
        archive(entry);
        if (mapping.Add(std::move(entry)) != source::SourceMapAddResult::Added)
            throw std::runtime_error("Invalid initialization source provenance");
    }
}

void Transfer(Archive& archive, hash_register::SymbolRegistry& registry)
{
    bool frozen = registry.IsFrozen();
    archive(frozen);
    if (!archive.Reading()) return archive(registry.Entries());
    const auto count = archive.Count(0);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        hash_register::SymbolRegistry::Entry entry;
        archive(entry);
        if (registry.Intern(entry.domain, entry.text, entry.id) != hash_register::SymbolRegistry::InternResult::Added)
            throw std::runtime_error("Duplicate symbol in initialization data");
    }
    if (frozen) registry.Freeze();
}

void Transfer(Archive& archive, kernel::AlgorithmSemanticExpression& value)
{
    archive(value.nodes, value.root);
}

void Transfer(Archive& archive, kernel::AlgorithmSemanticScope& value)
{
    archive(value.collection, value.graphStart, value.graphGoal, value.graphCost, value.graphFrom, value.graphFromSlot,
        value.graphNodeLimit, value.graphIncludeStart, value.graphOrder, value.graphDistanceAvailable, value.name,
        value.contextSlot, value.root, value.contextName, value.sourceContextSlot, value.role, value.roleSlot,
        value.contextRole, value.queryKind, value.queryType, value.staticDefinition, value.staticDefinitionType,
        value.requiredEntityType, value.steps, value.filters, value.subjectKind, value.type, value.sourceSpan);
    archive.Deferred(value.graphNeighbors);
    archive.Deferred(value.predicates);
}

void Transfer(Archive& archive, kernel::AlgorithmSemanticPredicate& value)
{
    archive(value.kind, value.compatibilityEncoding, value.literal, value.scope, value.left, value.right, value.compare,
        value.queryKind, value.queryType, value.minimumCount, value.maximumCount, value.eventType, value.rngStream,
        value.rngOffset, value.rngModulo, value.rngEquals, value.sourceSpan);
    archive.Deferred(value.children);
}

void Transfer(Archive& archive, kernel::AlgorithmSemanticEffectBlock& value)
{
    archive(value.scope, value.trigger, value.requireTrigger, value.minimumMatches, value.maximumMatches,
        value.effects, value.sequence, value.selectionStream, value.weights, value.templateCall, value.sourceSpan);
    archive.Deferred(value.blocks);
}

void Transfer(Archive& archive, kernel::AlgorithmSemanticAggregate& value)
{
    archive(value.reducer, value.skipMissing);
    archive.Deferred(value.scope);
    archive.Deferred(value.value);
}

void Transfer(Archive& archive, kernel::AlgorithmSemanticTemplateCall& value)
{
    archive(value.targetContext, value.targetContextSlot, value.arguments, value.captures, value.legacyLocalCount);
    archive.Deferred(value.definition);
    archive.Deferred(value.program);
}

void Transfer(Archive& archive, kernel::MechanismValue& value)
{
    using Value = kernel::MechanismValue;
    struct Collections
    {
        std::unordered_map<const void*, std::uint32_t> written;
        std::vector<Value> restored;
    };
    struct Entry
    {
        Value* current;
        std::uint32_t complete;
    };
    std::vector<Entry> stack;
    const auto visit = [&](Value& item)
    {
        auto kind = static_cast<std::uint8_t>(item.data.index());
        archive(kind);
        const auto collection = [&](const auto* storage) {
            std::uint32_t index = 0;
            if (!archive.Reading())
            {
                bool first = true;
                if (storage && storage->StorageUseCount() > 1)
                {
                    auto& written = archive.References<Collections>().written;
                    const auto [position, inserted] = written.try_emplace(storage->StorageIdentity(),
                        static_cast<std::uint32_t>(written.size() + 1));
                    index = position->second;
                    first = inserted;
                }
                archive(index);
                return first;
            }
            archive(index);
            if (!index) return true;
            auto& restored = archive.References<Collections>().restored;
            if (index <= restored.size())
            {
                if (restored[index - 1].data.index() != kind)
                    throw std::runtime_error("Cyclic or mismatched initialization collection");
                item = restored[index - 1];
                return false;
            }
            if (index != restored.size() + 1) throw std::runtime_error("Unknown initialization collection");
            restored.emplace_back();
            stack.push_back({&item, index});
            return true;
        };
        const auto scalar = [&](auto initial) {
            using Type = decltype(initial);
            if (archive.Reading()) item.data.emplace<Type>();
            archive(std::get<Type>(item.data));
        };
        switch (static_cast<kernel::MechanismValueKind>(kind))
        {
        case kernel::MechanismValueKind::Null:
            if (archive.Reading()) item.data.emplace<std::monostate>();
            break;
        case kernel::MechanismValueKind::Boolean: scalar(false); break;
        case kernel::MechanismValueKind::Integer: scalar(std::int64_t{}); break;
        case kernel::MechanismValueKind::Decimal: scalar(double{}); break;
        case kernel::MechanismValueKind::String: scalar(std::string{}); break;
        case kernel::MechanismValueKind::Reference: scalar(kernel::MechanismReference{}); break;
        case kernel::MechanismValueKind::List:
        {
            if (!collection(std::get_if<Value::List>(&item.data))) break;
            if (archive.Reading())
            {
                auto& list = item.data.emplace<Value::List>();
                const auto count = archive.Count(0);
                archive.Charge(count * sizeof(Value));
                list.resize(count);
                for (std::size_t index = 0; index < list.size(); ++index) stack.push_back({&list[index], 0});
            }
            else
            {
                const auto& list = std::get<Value::List>(item.data);
                archive.Count(list.size());
                for (const auto& member : list) stack.push_back({const_cast<Value*>(&member), 0});
            }
            break;
        }
        case kernel::MechanismValueKind::Object:
        {
            if (!collection(std::get_if<Value::Object>(&item.data))) break;
            if (archive.Reading())
            {
                auto& object = item.data.emplace<Value::Object>();
                const auto count = archive.Count(0);
                archive.Charge(count * (sizeof(Value) + sizeof(std::string)));
                std::vector<std::string> keys(count);
                for (auto& key : keys)
                {
                    archive(key);
                    if (!object.emplace(key, Value{}).second) throw std::runtime_error("Duplicate object key");
                }
                for (const auto& key : keys) stack.push_back({object.Mutable(key), 0});
            }
            else
            {
                const auto& object = std::get<Value::Object>(item.data);
                archive.Count(object.size());
                for (const auto& [key, member] : object)
                {
                    archive(key);
                    stack.push_back({const_cast<Value*>(&member), 0});
                }
            }
            break;
        }
        default: throw std::runtime_error("Invalid initialization value kind");
        }
    };
    visit(value);
    while (!stack.empty())
    {
        const auto [current, complete] = stack.back();
        stack.pop_back();
        if (complete) archive.References<Collections>().restored[complete - 1] = *current;
        else visit(*current);
    }
}

void Transfer(Archive& archive, kernel::SharedMechanismValues& values)
{
    if (archive.Reading())
    {
        kernel::SharedMechanismValues::Values records;
        archive(records);
        values = kernel::SharedMechanismValues(std::move(records));
    }
    else
    {
        archive.Count(values.size());
        for (const auto& value : values) archive(value);
    }
}

void PrepareScripts(authoring::AuthoringRuntimeData& content, std::size_t workers)
{
    kernel::InitializationAccess::Scripts(content, workers);
}

void Transfer(Archive& archive, authoring::AuthoringRuntimeData& content)
{
    archive(content.catalog, content.staticDefinitions, content.presentationAssets,
        content.presentationFingerprint, content.nativeCommands, content.luaModules);
    if (archive.Reading())
    {
        const auto workers = archive.References<ScriptPreparation>().workers;
        archive.OnComplete([&content, workers] { PrepareScripts(content, workers); });
    }
}

}
