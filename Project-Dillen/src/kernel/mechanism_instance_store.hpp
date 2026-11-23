#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <memory>

#include "mechanism_command.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_instance.hpp"
#include "mechanism_transaction.hpp"
#include "ordered_shared_map.hpp"

namespace dillen::persistence {
class RuntimePersistenceService;
}

namespace dillen::world {
struct WorldMemoryInspector;
}

namespace dillen::kernel {

enum class MechanismInstanceCreateResult
{
    Created,
    RuntimeCatalogNotFrozen,
    SpawnMissing,
    DefinitionMissing,
    IdCollision,
    // A required role slot was left empty. Spawn creation catches this at
    // registration; Definition creation has no Spawn to catch it, so the
    // store itself does.
    RoleBindingMissing,
    LayoutMissing
};

class MechanismInstanceStore
{
public:
    using InstanceMap = OrderedSharedMap<MechanismInstanceId, MechanismInstance>;

    MechanismInstanceCreateResult CreateFromDefinition(
        MechanismDefinitionId definition,
        const FrozenRuntimeCatalog& catalog,
        std::uint64_t currentTick,
        MechanismInstanceId& outputId
    );
    MechanismInstanceCreateResult CreateFromSpawn(
        MechanismSpawnDefinitionId spawn,
        const FrozenRuntimeCatalog& catalog,
        std::uint64_t currentTick,
        MechanismInstanceId& outputId
    );
    MechanismTransactionResult ApplyTransaction(
        const std::vector<MechanismCommand>& commands,
        const FrozenRuntimeCatalog& catalog,
        std::uint64_t currentTick
    );
    void Clear();
    bool Empty() const noexcept;
    std::size_t Size() const noexcept;
    const MechanismInstance* Find(MechanismInstanceId id) const;
    const std::vector<MechanismInstanceId>& FindByDefinition(
        MechanismDefinitionId definition
    ) const;
    const std::vector<MechanismInstanceId>& FindByType(
        MechanismTypeId type
    ) const;
    const InstanceMap& All() const noexcept;

private:
    friend class persistence::RuntimePersistenceService;
    friend struct world::WorldMemoryInspector;

    struct Data
    {
        InstanceMap instances;
        OrderedSharedMap<MechanismDefinitionId, std::vector<MechanismInstanceId>>
            instancesByDefinition;
        OrderedSharedMap<MechanismTypeId, std::vector<MechanismInstanceId>>
            instancesByType;
        OrderedSharedMap<MechanismDefinitionId, std::uint64_t>
            nextOrdinalByDefinition;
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
