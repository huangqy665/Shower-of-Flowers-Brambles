#include "component_store.hpp"

#include <algorithm>
#include <utility>

#include "sorted_id_index.hpp"

namespace dillen::world {

namespace {

const std::vector<kernel::EntityId>& EmptyEntityIds()
{
    static const std::vector<kernel::EntityId> empty;
    return empty;
}

const std::vector<kernel::ComponentTypeId>& EmptyComponentTypeIds()
{
    static const std::vector<kernel::ComponentTypeId> empty;
    return empty;
}

}

ComponentValues::ComponentValues(Values values)
    : values_(std::move(values))
{
}

ComponentValues::ComponentValues(kernel::SharedMechanismValues values)
    : values_(std::move(values))
{
}

const ComponentValues::Values& ComponentValues::Read() const
{
    return values_.Read();
}

void ComponentValues::Set(std::size_t index, kernel::SharedMechanismValue value)
{
    values_.Set(index, std::move(value));
}

ComponentAttachResult ComponentStore::Attach(
    kernel::EntityId owner,
    const kernel::CompiledEntityComponentDefinition& component,
    const EntityRegistry& entities
)
{
    if (entities.Find(owner) == nullptr)
    {
        return ComponentAttachResult::OwnerMissing;
    }
    if (!component.type || component.schemaVersion == 0)
    {
        return ComponentAttachResult::InvalidComponent;
    }
    const ComponentKey key{owner, component.type};
    if (Read().components.count(key) != 0)
    {
        return ComponentAttachResult::DuplicateComponent;
    }
    Data& data = Mutable();
    data.components.emplace(key, ComponentRecord{
        owner,
        component.type,
        component.schemaVersion,
        component.initialValues
    });
    kernel::InsertSortedId(data.ownersByType[component.type], owner);
    kernel::InsertSortedId(data.typesByOwner[owner], component.type);
    return ComponentAttachResult::Attached;
}

ComponentFieldSetResult ComponentStore::SetField(
    kernel::EntityId owner,
    kernel::ComponentTypeId type,
    kernel::ComponentFieldSlotId field,
    kernel::MechanismValue value,
    const EntityRegistry& entities,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::MechanismValue& previousValue,
    bool capturePrevious
)
{
    kernel::MechanismValue previous;
    const auto* record = capturePrevious ? Find(owner, type) : nullptr;
    if (record && field && field.value < record->values.size())
        previous = record->values[field.value];
    kernel::SharedMechanismValue ignored;
    const auto result = SetField(owner, type, field,
        kernel::SharedMechanismValue(std::move(value)), entities, catalog,
        ignored, false);
    previousValue = result == ComponentFieldSetResult::Updated || result == ComponentFieldSetResult::Unchanged
        ? std::move(previous) : kernel::MechanismValue{};
    return result;
}

ComponentFieldSetResult ComponentStore::SetField(
    kernel::EntityId owner,
    kernel::ComponentTypeId type,
    kernel::ComponentFieldSlotId field,
    kernel::SharedMechanismValue value,
    const EntityRegistry& entities,
    const kernel::FrozenRuntimeCatalog& catalog,
    kernel::SharedMechanismValue& previousValue,
    bool capturePrevious
)
{
    previousValue = {};
    if (entities.Find(owner) == nullptr)
    {
        return ComponentFieldSetResult::OwnerMissing;
    }
    // Validate against the shared payload and only clone once the write is
    // certain: a rejected or no-op SetField must not cost a store copy, and
    // "set a field to the value it already holds" is common.
    const ComponentRecord* reader = Find(owner, type);
    if (reader == nullptr)
    {
        return ComponentFieldSetResult::ComponentMissing;
    }
    const ComponentRecord& component = *reader;
    const kernel::CompiledComponentLayout* layout =
        catalog.FindComponentLayout(type, component.schemaVersion);
    if (layout == nullptr)
    {
        return ComponentFieldSetResult::LayoutMissing;
    }
    if (!field
        || field.value >= layout->fields.size()
        || field.value >= component.values.size())
    {
        return ComponentFieldSetResult::UnknownField;
    }
    if (!kernel::MechanismValueMatchesSchema(
            layout->fields[field.value],
            value.Read()))
    {
        return ComponentFieldSetResult::InvalidValue;
    }
    if (capturePrevious)
    {
        previousValue = component.values.Handle(field.value);
    }
    if (component.values[field.value] == value.Read())
    {
        return ComponentFieldSetResult::Unchanged;
    }
    Mutable().components.at({owner, type}).values.Set(field.value, std::move(value));
    return ComponentFieldSetResult::Updated;
}

std::vector<ComponentRecord> ComponentStore::RemoveOwner(
    kernel::EntityId owner
)
{
    std::vector<ComponentRecord> removed;
    const std::vector<kernel::ComponentTypeId> types = FindTypes(owner);
    if (types.empty()) return removed;
    Data& data = Mutable();
    removed.reserve(types.size());
    for (const kernel::ComponentTypeId type : types)
    {
        const auto* component = data.components.get({owner, type});
        if (component == nullptr) continue;
        removed.push_back(*component);
        data.components.erase({owner, type});
        if (data.ownersByType.count(type) != 0)
        {
            auto& owners = data.ownersByType.at(type);
            owners.erase(
                std::remove(
                    owners.begin(),
                    owners.end(),
                    owner
                ),
                owners.end()
            );
            if (owners.empty()) data.ownersByType.erase(type);
        }
    }
    data.typesByOwner.erase(owner);
    return removed;
}

void ComponentStore::Clear()
{
    if (Empty()) return;
    if (data_.use_count() > 1)
    {
        data_ = std::make_shared<Data>();
        return;
    }
    Data& data = Mutable();
    data.components.clear();
    data.ownersByType.clear();
    data.typesByOwner.clear();
}

bool ComponentStore::Empty() const noexcept
{
    return Read().components.empty();
}

std::size_t ComponentStore::Size() const noexcept
{
    return Read().components.size();
}

const ComponentRecord* ComponentStore::Find(
    kernel::EntityId owner,
    kernel::ComponentTypeId type
) const
{
    return Read().components.get({owner, type});
}

const std::vector<kernel::EntityId>& ComponentStore::FindOwners(
    kernel::ComponentTypeId type
) const
{
    const auto* owners = Read().ownersByType.get(type);
    return owners == nullptr
        ? EmptyEntityIds()
        : *owners;
}

const std::vector<kernel::ComponentTypeId>& ComponentStore::FindTypes(
    kernel::EntityId owner
) const
{
    const auto* types = Read().typesByOwner.get(owner);
    return types == nullptr
        ? EmptyComponentTypeIds()
        : *types;
}

const ComponentStore::ComponentMap& ComponentStore::All() const noexcept
{
    return Read().components;
}

}
