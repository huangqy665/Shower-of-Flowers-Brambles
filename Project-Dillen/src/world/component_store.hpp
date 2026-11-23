#pragma once

#include <cstddef>
#include <utility>
#include <vector>
#include <memory>

#include "entity_registry.hpp"
#include "ordered_shared_map.hpp"
#include "shared_mechanism_values.hpp"

namespace dillen::persistence {
class RuntimePersistenceService;
}

namespace dillen::world {

class ComponentValues
{
public:
    using Values = std::vector<kernel::MechanismValue>;
    using const_iterator = kernel::SharedMechanismValues::const_iterator;

    ComponentValues() = default;
    ComponentValues(Values values);
    ComponentValues(kernel::SharedMechanismValues values);

    const Values& Read() const;
    bool empty() const noexcept { return values_.empty(); }
    std::size_t size() const noexcept { return values_.size(); }
    const kernel::MechanismValue* data() const
    {
        return Read().data();
    }
    const kernel::MechanismValue& operator[](std::size_t index) const
    {
        return values_[index];
    }
    const kernel::MechanismValue& at(std::size_t index) const
    {
        return values_.at(index);
    }
    const kernel::SharedMechanismValue& Handle(std::size_t index) const
    {
        return values_.Handle(index);
    }
    const_iterator begin() const noexcept { return values_.begin(); }
    const_iterator end() const noexcept { return values_.end(); }
    const void* StorageIdentity() const noexcept { return values_.StorageIdentity(); }
    long StorageUseCount() const noexcept { return values_.StorageUseCount(); }

private:
    friend class ComponentStore;
    friend struct WorldMemoryInspector;

    void Set(std::size_t index, kernel::SharedMechanismValue value);

    kernel::SharedMechanismValues values_;
};

struct ComponentRecord
{
    kernel::EntityId owner;
    kernel::ComponentTypeId type;
    std::uint32_t schemaVersion = 0;
    ComponentValues values;
};

enum class ComponentAttachResult
{
    Attached,
    OwnerMissing,
    InvalidComponent,
    DuplicateComponent
};

enum class ComponentFieldSetResult
{
    Updated,
    Unchanged,
    OwnerMissing,
    ComponentMissing,
    LayoutMissing,
    UnknownField,
    InvalidValue
};

class ComponentStore
{
public:
    using ComponentKey = std::pair<kernel::EntityId, kernel::ComponentTypeId>;
    using ComponentMap = kernel::OrderedSharedMap<ComponentKey, ComponentRecord>;

    ComponentAttachResult Attach(
        kernel::EntityId owner,
        const kernel::CompiledEntityComponentDefinition& component,
        const EntityRegistry& entities
    );
    ComponentFieldSetResult SetField(
        kernel::EntityId owner,
        kernel::ComponentTypeId type,
        kernel::ComponentFieldSlotId field,
        kernel::SharedMechanismValue value,
        const EntityRegistry& entities,
        const kernel::FrozenRuntimeCatalog& catalog,
        kernel::SharedMechanismValue& previousValue,
        bool capturePrevious = true
    );
    ComponentFieldSetResult SetField(
        kernel::EntityId owner,
        kernel::ComponentTypeId type,
        kernel::ComponentFieldSlotId field,
        kernel::MechanismValue value,
        const EntityRegistry& entities,
        const kernel::FrozenRuntimeCatalog& catalog,
        kernel::MechanismValue& previousValue,
        bool capturePrevious = true
    );
    std::vector<ComponentRecord> RemoveOwner(kernel::EntityId owner);
    void Clear();
    bool Empty() const noexcept;
    std::size_t Size() const noexcept;
    const ComponentRecord* Find(
        kernel::EntityId owner,
        kernel::ComponentTypeId type
    ) const;
    const std::vector<kernel::EntityId>& FindOwners(
        kernel::ComponentTypeId type
    ) const;
    const std::vector<kernel::ComponentTypeId>& FindTypes(
        kernel::EntityId owner
    ) const;
    const ComponentMap& All() const noexcept;

private:
    friend class persistence::RuntimePersistenceService;
    friend struct WorldMemoryInspector;

    struct Data
    {
        ComponentMap components;
        kernel::OrderedSharedMap<kernel::ComponentTypeId, std::vector<kernel::EntityId>>
            ownersByType;
        kernel::OrderedSharedMap<kernel::EntityId, std::vector<kernel::ComponentTypeId>>
            typesByOwner;
    };

    const Data& Read() const noexcept { return *data_; }
    Data& Mutable()
    {
        if (data_.use_count() > 1)
        {
            data_ = std::make_shared<Data>(*data_);
        }
        return *data_;
    }

    std::shared_ptr<Data> data_ = std::make_shared<Data>();
};

}
