#include <algorithm>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "algorithm_registry.hpp"
#include "component_schema.hpp"
#include "entity_definition_registry.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "mechanism_definition_registry.hpp"
#include "mechanism_schema_registry.hpp"
#include "mechanism_spawn_definition_registry.hpp"
#include "package_lock.hpp"
#include "package_manifest.hpp"
#include "ruleset.hpp"
#include "runtime_compiler.hpp"
#include "world_transaction_executor.hpp"
#include "world_memory.hpp"

namespace dillen::kernel {

struct OrderedSharedMapProbe
{
    template <class Map>
    static const void* Root(const Map& map)
    {
        return map.root_.get();
    }

    template <class Map>
    static int Height(const Map& map)
    {
        return map.root_ ? map.root_->height : 0;
    }

    template <class Map>
    static std::size_t PathLength(const Map& map, const typename Map::key_type& key)
    {
        std::size_t length = 0;
        const auto* node = map.root_.get();
        while (node != nullptr)
        {
            ++length;
            if (key < node->entry->first) node = node->left.get();
            else if (node->entry->first < key) node = node->right.get();
            else return length;
        }
        return 0;
    }

    template <class Map>
    static std::size_t SharedNodes(const Map& left, const Map& right)
    {
        std::size_t shared = 0;
        for (const auto& entry : left)
        {
            if (left.FindNode(entry.first) == right.FindNode(entry.first))
                ++shared;
        }
        return shared;
    }

    template <class Map>
    static bool Valid(const Map& map)
    {
        std::size_t count = 0;
        if (ValidateNode(map.root_.get(), count) < 0 || count != map.size())
            return false;
        const typename Map::key_type* previous = nullptr;
        for (const auto& entry : map)
        {
            if (previous != nullptr && !(*previous < entry.first)) return false;
            previous = &entry.first;
        }
        return true;
    }

private:
    template <class Node>
    static int ValidateNode(const Node* node, std::size_t& count)
    {
        if (node == nullptr) return 0;
        if (!node->entry) return -1;
        ++count;
        const int left = ValidateNode(node->left.get(), count);
        const int right = ValidateNode(node->right.get(), count);
        if (left < 0 || right < 0 || left - right > 1 || right - left > 1
            || node->height != 1 + std::max(left, right)) return -1;
        return node->height;
    }
};

}

namespace {

struct CopyCountedValue
{
    inline static std::size_t copies = 0;
    int value = 0;

    explicit CopyCountedValue(int initial = 0) : value(initial) {}
    CopyCountedValue(const CopyCountedValue& other) : value(other.value)
    {
        ++copies;
    }
    CopyCountedValue& operator=(const CopyCountedValue& other)
    {
        value = other.value;
        ++copies;
        return *this;
    }
    CopyCountedValue(CopyCountedValue&&) = default;
    CopyCountedValue& operator=(CopyCountedValue&&) = default;
};

bool CheckOrderedSharedMap()
{
    using dillen::kernel::OrderedSharedMap;
    using Probe = dillen::kernel::OrderedSharedMapProbe;
    using Map = OrderedSharedMap<int, CopyCountedValue>;
    static_assert(std::is_same_v<decltype(*std::declval<Map&>().begin()),
        const Map::value_type&>);
    static_assert(std::is_same_v<decltype(std::declval<Map&>().get(0)),
        const CopyCountedValue*>);

    Map original;
    for (int index = 0; index < 511; ++index)
    {
        const int key = (index * 173) % 511;
        original.emplace(key, CopyCountedValue(key));
    }
    if (!Probe::Valid(original) || original.size() != 511) return false;
    CopyCountedValue::copies = 0;
    Map staged = original;
    if (Probe::Root(staged) != Probe::Root(original)
        || CopyCountedValue::copies != 0) return false;
    staged.at(180).value = -180;
    if (CopyCountedValue::copies != 1
        || Probe::SharedNodes(staged, original)
            != original.size() - Probe::PathLength(original, 180)
        || original.get(180)->value != 180
        || staged.at(180).value != -180) return false;
    for (const auto& entry : original)
    {
        if (entry.first != 180 && staged.get(entry.first) != &entry.second)
            return false;
    }
    const auto* root = Probe::Root(staged);
    const auto* edited = staged.get(180);
    staged.at(180).value = -181;
    if (CopyCountedValue::copies != 1 || staged.get(180) != edited
        || Probe::Root(staged) != root) return false;

    const Map retained = staged;
    root = Probe::Root(staged);
    CopyCountedValue::copies = 0;
    if (staged.emplace(180, CopyCountedValue(100)).second
        || staged.erase(900) != 0 || staged.count(900) != 0
        || staged.find(900) != staged.end()) return false;
    try
    {
        staged.at(900);
        return false;
    }
    catch (const std::out_of_range&)
    {
    }
    if (Probe::Root(staged) != root || CopyCountedValue::copies != 0)
        return false;
    if (!staged.emplace(900, CopyCountedValue(900)).second
        || CopyCountedValue::copies != 0 || !Probe::Valid(staged)
        || Probe::SharedNodes(retained, staged)
            < retained.size() - 3 * static_cast<std::size_t>(Probe::Height(retained)))
        return false;
    if (staged.erase(255) != 1 || retained.get(255) == nullptr
        || CopyCountedValue::copies != 0 || !Probe::Valid(staged)) return false;

    Map replacement = original;
    CopyCountedValue::copies = 0;
    if (replacement.insert_or_assign(180, CopyCountedValue(-180)).second
        || CopyCountedValue::copies != 0
        || replacement.get(180)->value != -180 || original.get(180)->value != 180
        || Probe::SharedNodes(original, replacement)
            != original.size() - Probe::PathLength(original, 180)) return false;
    for (const auto& entry : original)
    {
        if (entry.first != 180 && replacement.get(entry.first) != &entry.second)
            return false;
    }
    const int aliasedKey = replacement.begin()->first;
    if (replacement.insert_or_assign(replacement.begin()->first, CopyCountedValue(-1)).second
        || replacement.get(aliasedKey)->value != -1
        || CopyCountedValue::copies != 0
        || !replacement.insert_or_assign(900, CopyCountedValue(900)).second
        || !Probe::Valid(replacement)) return false;
    std::map<int, CopyCountedValue> saved;
    saved.emplace(-1, CopyCountedValue(-1));
    saved = std::as_const(replacement);
    Map restored;
    restored.emplace(-2, CopyCountedValue(-2));
    restored = saved;
    const auto sameEntries = [](const auto& left, const auto& right) {
        return left.first == right.first && left.second.value == right.second.value;
    };
    if (!Probe::Valid(restored)
        || !std::equal(replacement.begin(), replacement.end(),
            saved.begin(), saved.end(), sameEntries)
        || !std::equal(restored.begin(), restored.end(),
            saved.begin(), saved.end(), sameEntries)) return false;
    CopyCountedValue::copies = 0;
    const Map restoredSnapshot = restored;
    if (Probe::Root(restored) != Probe::Root(restoredSnapshot)
        || CopyCountedValue::copies != 0) return false;

    for (const auto& entry : original)
    {
        auto found = original.find(entry.first);
        const auto copied = found++;
        if (copied->first != entry.first
            || (found == original.end()) != (entry.first == 510)
            || (found != original.end() && found->first != entry.first + 1))
            return false;
    }

    OrderedSharedMap<int, int> aligned;
    for (int index = 0; index < 2048; ++index) aligned.emplace(index, index);
    auto edits = aligned;
    std::vector<int> changed;
    const auto visit = [&](const auto& before, const auto& after) {
        changed.push_back(before.first);
        return before.first == after.first && after.second - before.second == 1;
    };
    if (!aligned.VisitAlignedChanges(edits, visit) || !changed.empty()) return false;
    for (const int index : {2021, 0, 2047, 507}) ++edits.at(index);
    if (!aligned.VisitAlignedChanges(edits, visit)
        || changed != std::vector<int>{0, 507, 2021, 2047}) return false;
    if (aligned.VisitAlignedChanges(edits, [](const auto&, const auto&) { return false; })) return false;
    edits.erase(507);
    if (aligned.VisitAlignedChanges(edits, visit)) return false;
    edits.emplace(2048, 2048);
    if (aligned.VisitAlignedChanges(edits, visit)) return false;

    OrderedSharedMap<int, int> changing;
    std::map<int, int> expected;
    const auto matches = [&expected](const auto& actual)
    {
        return Probe::Valid(actual)
            && std::equal(actual.begin(), actual.end(),
                expected.begin(), expected.end(),
                [](const auto& left, const auto& right) {
                    return left.first == right.first && left.second == right.second;
                });
    };
    for (int key = 0; key < 257; ++key)
    {
        changing.emplace(key, key);
        expected.emplace(key, key);
        if (!matches(changing)) return false;
    }
    std::uint32_t state = 1234567;
    for (int step = 0; step < 2048; ++step)
    {
        const auto frozen = changing;
        const auto frozenExpected = expected;
        state = state * 1664525u + 1013904223u;
        const int key = static_cast<int>((state >> 8) % 257);
        if ((state & 3u) == 0)
        {
            if (changing.erase(key) != expected.erase(key)) return false;
        }
        else if ((state & 3u) == 1)
        {
            if (changing.emplace(key, step).second
                != expected.emplace(key, step).second) return false;
        }
        else if ((state & 3u) == 2)
        {
            if (changing.insert_or_assign(key, step).second
                != expected.insert_or_assign(key, step).second) return false;
        }
        else
        {
            changing[key] = step;
            expected[key] = step;
        }
        if (!matches(changing) || !Probe::Valid(frozen)
            || !std::equal(frozen.begin(), frozen.end(),
                frozenExpected.begin(), frozenExpected.end(),
                [](const auto& left, const auto& right) {
                    return left.first == right.first && left.second == right.second;
                })) return false;
    }
    for (int index = 0; index < 257; ++index)
    {
        const auto frozen = changing;
        const int key = (index * 73) % 257;
        if (changing.erase(key) != expected.erase(key)
            || !matches(changing) || !Probe::Valid(frozen)) return false;
    }
    if (!changing.empty()) return false;
    Map moved = std::move(staged);
    if (!staged.empty() || staged.begin() != staged.end()
        || !Probe::Valid(moved)) return false;
    staged = std::move(moved);
    if (!moved.empty() || !Probe::Valid(staged)) return false;
    staged.clear();
    return staged.empty() && staged.begin() == staged.end()
        && Probe::Valid(original) && Probe::Valid(retained);
}

bool CheckComponentCopyOnWrite(
    const dillen::world::AuthoritativeWorld& source,
    const dillen::kernel::FrozenRuntimeCatalog& catalog,
    dillen::kernel::EntityId first,
    dillen::kernel::EntityId second,
    dillen::kernel::ComponentTypeId type,
    dillen::kernel::ComponentFieldSlotId field
)
{
    using namespace dillen;
    using namespace dillen::kernel;

    static_assert(std::is_same_v<
        decltype(std::declval<world::ComponentValues&>()[0]),
        const MechanismValue&>);
    static_assert(std::is_same_v<
        decltype(*std::declval<world::ComponentValues&>().begin()),
        const MechanismValue&>);
    static_assert(std::is_same_v<
        decltype(std::declval<world::ComponentValues&>().Read()),
        const std::vector<MechanismValue>&>);

    const world::ComponentStore& original = source.Components();
    world::ComponentStore staged = original;
    const auto* originalMap = &original.All();
    const auto* firstValues = original.Find(first, type)->values.StorageIdentity();
    const auto* secondValues = original.Find(second, type)->values.StorageIdentity();
    const auto* firstRecord = original.Find(first, type);
    const auto* secondRecord = original.Find(second, type);
    const auto* owners = &original.FindOwners(type);
    const auto* types = &original.FindTypes(first);
    const MechanismValue originalValue = original.Find(first, type)->values[field.value];
    const CompiledEntityComponentDefinition definition{
        type,
        original.Find(first, type)->schemaVersion,
        original.Find(first, type)->values.Read()
    };
    MechanismValue previous;
    if (&staged.All() != originalMap
        || staged.Find(first, type)->values.StorageIdentity() != firstValues
        || staged.Find(second, type)->values.StorageIdentity() != secondValues
        || staged.Attach({}, definition, source.Entities())
            != world::ComponentAttachResult::OwnerMissing
        || staged.Attach(first, {}, source.Entities())
            != world::ComponentAttachResult::InvalidComponent
        || staged.Attach(first, definition, source.Entities())
            != world::ComponentAttachResult::DuplicateComponent
        || staged.SetField({}, type, field, originalValue,
            source.Entities(), catalog, previous)
            != world::ComponentFieldSetResult::OwnerMissing
        || staged.SetField(first, {}, field, originalValue,
            source.Entities(), catalog, previous)
            != world::ComponentFieldSetResult::ComponentMissing
        || staged.SetField(first, type, field, originalValue,
            source.Entities(), FrozenRuntimeCatalog{}, previous)
            != world::ComponentFieldSetResult::LayoutMissing
        || staged.SetField(first, type, {}, originalValue,
            source.Entities(), catalog, previous)
            != world::ComponentFieldSetResult::UnknownField
        || staged.SetField(first, type,
            ComponentFieldSlotId{static_cast<std::uint32_t>(
                definition.initialValues.size())}, originalValue,
            source.Entities(), catalog, previous)
            != world::ComponentFieldSetResult::UnknownField
        || staged.SetField(first, type, field, MechanismValue("invalid"),
            source.Entities(), catalog, previous)
            != world::ComponentFieldSetResult::InvalidValue
        || !staged.RemoveOwner({}).empty()
        || staged.SetField(first, type, field, originalValue,
            source.Entities(), catalog, previous)
            != world::ComponentFieldSetResult::Unchanged
        || previous != originalValue
        || &staged.All() != originalMap
        || staged.Find(first, type)->values.StorageIdentity() != firstValues
        || staged.Find(second, type)->values.StorageIdentity() != secondValues)
    {
        std::cerr << "Rejected or unchanged component operation detached storage\n";
        return false;
    }

    if (staged.SetField(first, type, field, MechanismValue(std::int64_t{101}),
            source.Entities(), catalog, previous)
            != world::ComponentFieldSetResult::Updated
        || previous != originalValue
        || &staged.All() == originalMap
        || staged.Find(first, type)->values.StorageIdentity() == firstValues
        || staged.Find(second, type)->values.StorageIdentity() != secondValues
        || staged.Find(first, type) == firstRecord
        || staged.Find(second, type) != secondRecord
        || &staged.FindOwners(type) != owners
        || &staged.FindTypes(first) != types
        || staged.Find(first, type)->values[field.value]
            != MechanismValue(std::int64_t{101})
        || original.Find(first, type)->values[field.value] != originalValue
        || staged.FindOwners(type) != original.FindOwners(type)
        || staged.FindTypes(first) != original.FindTypes(first)
        || !std::equal(staged.All().begin(), staged.All().end(),
            original.All().begin(), original.All().end(),
            [](const auto& left, const auto& right) {
                return left.first == right.first;
            }))
    {
        std::cerr << "Component write copied unrelated records or indexes\n";
        return false;
    }

    const auto* detachedMap = &staged.All();
    const auto* detachedValues = staged.Find(first, type)->values.StorageIdentity();
    if (staged.SetField(first, type, field, MechanismValue(std::int64_t{102}),
            source.Entities(), catalog, previous)
            != world::ComponentFieldSetResult::Updated
        || previous != MechanismValue(std::int64_t{101})
        || &staged.All() != detachedMap
        || staged.Find(first, type)->values.StorageIdentity() != detachedValues)
    {
        std::cerr << "Exclusive component write unnecessarily copied values\n";
        return false;
    }
    const world::ComponentRecord retained = *staged.Find(first, type);
    if (retained.values.StorageIdentity() != detachedValues
        || staged.SetField(first, type, field, MechanismValue(std::int64_t{103}),
            source.Entities(), catalog, previous)
            != world::ComponentFieldSetResult::Updated
        || previous != MechanismValue(std::int64_t{102})
        || &staged.All() != detachedMap
        || staged.Find(first, type)->values.StorageIdentity() == retained.values.StorageIdentity()
        || retained.values[field.value] != MechanismValue(std::int64_t{102})
        || original.Find(first, type)->values[field.value] != originalValue)
    {
        std::cerr << "Retained component record was not immutable\n";
        return false;
    }

    world::ComponentStore removal = original;
    const auto removed = removal.RemoveOwner(first);
    if (removed.size() != 1
        || removed.front().values.StorageIdentity() != firstValues
        || removal.Find(first, type) != nullptr
        || removal.Find(second, type)->values.StorageIdentity() != secondValues
        || removal.FindOwners(type) != std::vector<EntityId>{second}
        || !removal.FindTypes(first).empty()
        || original.Find(first, type)->values.StorageIdentity() != firstValues
        || original.FindOwners(type).size() != 2)
    {
        std::cerr << "Component removal copied values or changed its snapshot\n";
        return false;
    }
    world::ComponentStore cleared = original;
    cleared.Clear();
    const world::ComponentStore emptySnapshot = cleared;
    cleared.Clear();
    if (!cleared.Empty()
        || &cleared.All() != &emptySnapshot.All()
        || !cleared.FindOwners(type).empty()
        || !cleared.FindTypes(first).empty()
        || original.Size() != 2
        || original.Find(first, type)->values.StorageIdentity() != firstValues
        || staged.Find(second, type)->values.StorageIdentity() != secondValues)
    {
        std::cerr << "Component clear changed shared storage or copied an empty store\n";
        return false;
    }
    return true;
}

bool CheckStoreMetadataSharing(
    const dillen::world::AuthoritativeWorld& source,
    const dillen::kernel::FrozenRuntimeCatalog& catalog,
    dillen::kernel::EntityDefinitionId firstDefinition,
    dillen::kernel::EntityDefinitionId secondDefinition,
    dillen::kernel::ComponentTypeId type,
    dillen::kernel::ComponentFieldSlotId field
)
{
    using namespace dillen;
    using namespace dillen::kernel;
    using Probe = kernel::OrderedSharedMapProbe;

    const auto& seed = *source.Components().Find(StableEntityId(firstDefinition), type);
    const CompiledEntityComponentDefinition component{
        type, seed.schemaVersion, seed.values.Read()};
    world::EntityRegistry entities;
    world::ComponentStore components;
    std::vector<EntityId> owners;
    std::vector<ComponentTypeId> auxiliaryTypes;
    for (std::uint64_t ordinal = 1; ordinal <= 512; ++ordinal)
    {
        EntityId owner;
        const auto definition = ordinal % 2 == 1 ? firstDefinition : secondDefinition;
        const auto auxiliary = StableComponentTypeId(
            "dillen.test.cow.auxiliary." + std::to_string(ordinal));
        if (entities.CreateFromDefinition(definition, catalog, owner, ordinal)
                != world::EntityCreateResult::Created
            || components.Attach(owner, component, entities)
                != world::ComponentAttachResult::Attached
            || components.Attach(owner, {auxiliary, 1, {}}, entities)
                != world::ComponentAttachResult::Attached) return false;
        owners.push_back(owner);
        auxiliaryTypes.push_back(auxiliary);
    }
    const world::EntityRegistry frozenEntities = entities;
    const auto* originalEntities = &entities.All();
    EntityId extra;
    if (entities.CreateFromDefinition(firstDefinition, catalog, extra, 1)
            != world::EntityCreateResult::IdCollision
        || &entities.All() != originalEntities
        || entities.CreateFromDefinition(firstDefinition, catalog, extra, 1000)
            != world::EntityCreateResult::Created
        || Probe::SharedNodes(frozenEntities.All(), entities.All())
            < frozenEntities.Size()
                - 3 * static_cast<std::size_t>(Probe::Height(frozenEntities.All()))
        || &entities.FindByDefinition(secondDefinition)
            != &frozenEntities.FindByDefinition(secondDefinition)
        || &entities.FindByDefinition(firstDefinition)
            == &frozenEntities.FindByDefinition(firstDefinition)
        || !Probe::Valid(entities.All())) return false;
    for (const EntityId owner : owners)
    {
        if (entities.Find(owner) != frozenEntities.Find(owner)) return false;
    }
    world::EntityRegistry removalEntities = frozenEntities;
    world::EntityRecord removedEntity;
    if (removalEntities.Remove(owners.front(), removedEntity)
            != world::EntityRemoveResult::Removed
        || removalEntities.Find(owners.front()) != nullptr
        || frozenEntities.Find(owners.front()) == nullptr
        || &removalEntities.FindByDefinition(secondDefinition)
            != &frozenEntities.FindByDefinition(secondDefinition)
        || &removalEntities.FindByType(removedEntity.type)
            == &frozenEntities.FindByType(removedEntity.type)
        || Probe::SharedNodes(frozenEntities.All(), removalEntities.All())
            < frozenEntities.Size()
                - 3 * static_cast<std::size_t>(Probe::Height(frozenEntities.All()))
        || !Probe::Valid(removalEntities.All())) return false;
    for (const EntityId owner : owners)
    {
        if (owner != owners.front()
            && removalEntities.Find(owner) != frozenEntities.Find(owner)) return false;
    }
    removalEntities.Clear();
    const world::EntityRegistry emptyEntities = removalEntities;
    removalEntities.Clear();
    if (!removalEntities.Empty() || frozenEntities.Size() != 512
        || &removalEntities.All() != &emptyEntities.All()) return false;

    const world::ComponentStore frozenComponents = components;
    world::ComponentStore attachment = components;
    const auto attachedType = auxiliaryTypes.back();
    if (attachment.Attach(owners.front(), {attachedType, 1, {}}, frozenEntities)
            != world::ComponentAttachResult::Attached
        || Probe::SharedNodes(frozenComponents.All(), attachment.All())
            < frozenComponents.Size()
                - 3 * static_cast<std::size_t>(Probe::Height(frozenComponents.All()))
        || &attachment.FindOwners(type) != &frozenComponents.FindOwners(type)
        || &attachment.FindOwners(attachedType) == &frozenComponents.FindOwners(attachedType)
        || attachment.FindOwners(attachedType).size() != 2
        || &attachment.FindTypes(owners.front()) == &frozenComponents.FindTypes(owners.front())
        || !Probe::Valid(attachment.All())) return false;
    for (const auto& entry : frozenComponents.All())
    {
        if (attachment.Find(entry.first.first, entry.first.second) != &entry.second)
            return false;
    }
    world::ComponentStore removal = frozenComponents;
    const auto removed = removal.RemoveOwner(owners.front());
    if (removed.size() != 2 || removal.Find(owners.front(), type) != nullptr
        || !removal.FindOwners(auxiliaryTypes.front()).empty()
        || !removal.FindTypes(owners.front()).empty()
        || &removal.FindOwners(type) == &frozenComponents.FindOwners(type)
        || removal.FindOwners(type).size() != 511
        || Probe::SharedNodes(frozenComponents.All(), removal.All())
            < frozenComponents.Size()
                - 6 * static_cast<std::size_t>(Probe::Height(frozenComponents.All()))
        || !Probe::Valid(removal.All())) return false;
    for (std::size_t index = 1; index < owners.size(); ++index)
    {
        const auto owner = owners[index];
        const auto auxiliary = auxiliaryTypes[index];
        if (removal.Find(owner, type) != frozenComponents.Find(owner, type)
            || removal.Find(owner, auxiliary) != frozenComponents.Find(owner, auxiliary)
            || &removal.FindTypes(owner) != &frozenComponents.FindTypes(owner)
            || &removal.FindOwners(auxiliary) != &frozenComponents.FindOwners(auxiliary)
            || &attachment.FindTypes(owner) != &frozenComponents.FindTypes(owner))
            return false;
    }

    world::AuthoritativeWorld largeWorld(
        frozenEntities, frozenComponents, {}, {}, {}, {}, 0, 0);
    runtime::KernelRuntime runtime(largeWorld, catalog);
    std::vector<runtime::WorldQuerySnapshotHandle> snapshots;
    snapshots.push_back(runtime.AcquireQuerySnapshot());
    for (std::size_t generation = 0; generation < 4; ++generation)
    {
        const auto owner = owners[generation * 101];
        const world::ComponentStore before = largeWorld.Components();
        const auto& beforeMap = before.All();
        const world::ComponentStore::ComponentKey key{owner, type};
        WorldTransaction update;
        update.commands.push_back(WorldCommand::SetComponentField(
            owner, type, field, MechanismValue(std::int64_t{10000}
                + static_cast<std::int64_t>(generation))));
        if (!runtime.ApplyImmediate(update, 0)) return false;
        snapshots.push_back(runtime.AcquireQuerySnapshot());
        const auto& after = largeWorld.Components();
        const auto& afterMap = after.All();
        if (!snapshots.back() || !snapshots[generation]
            || &afterMap != &snapshots.back()->Components().All()
            || Probe::Root(afterMap)
                != Probe::Root(snapshots.back()->Components().All())
            || Probe::Root(beforeMap)
                != Probe::Root(snapshots[generation]->Components().All())
            || Probe::SharedNodes(beforeMap, afterMap)
                != beforeMap.size() - Probe::PathLength(beforeMap, key)
            || before.Find(owner, type) == after.Find(owner, type)
            || before.Find(owner, type)->values.data() == after.Find(owner, type)->values.data()
            || !Probe::Valid(afterMap)
            || &before.FindOwners(type) != &after.FindOwners(type)) return false;
        for (const auto& entry : beforeMap)
        {
            if (entry.first != key
                && after.Find(entry.first.first, entry.first.second) != &entry.second)
                return false;
        }
        for (std::size_t index = 0; index < owners.size(); ++index)
        {
            if (&before.FindTypes(owners[index]) != &after.FindTypes(owners[index])
                || &before.FindOwners(auxiliaryTypes[index])
                    != &after.FindOwners(auxiliaryTypes[index])) return false;
        }
    }
    const auto* committed = &largeWorld.Components().All();
    const auto* publication = snapshots.back().get();
    WorldTransaction rejected;
    rejected.commands = {
        WorldCommand::SetComponentField(owners.front(), type, field,
            MechanismValue(std::int64_t{20000})),
        WorldCommand::SetComponentField({}, type, field, MechanismValue(std::int64_t{1}))
    };
    if (runtime.ApplyImmediate(rejected, 0)
        || &largeWorld.Components().All() != committed
        || runtime.AcquireQuerySnapshot().get() != publication) return false;
    for (const auto& snapshot : snapshots)
    {
        if (!snapshot || !Probe::Valid(snapshot->Components().All())
            || snapshot->Components().Size() != frozenComponents.Size()) return false;
    }
    return snapshots.front()->Components().Find(owners.front(), type)->values[field.value]
        == seed.values[field.value];
}

bool CheckRelationMetadataSharing(
    const dillen::kernel::FrozenRuntimeCatalog& catalog,
    dillen::kernel::EntityDefinitionId definitionId
)
{
    using namespace dillen;
    using namespace dillen::kernel;
    using Probe = OrderedSharedMapProbe;

    world::EntityRegistry entities;
    world::ComponentStore components;
    std::vector<EntityId> owners;
    const auto* definition = catalog.FindEntityDefinition(definitionId);
    if (definition == nullptr) return false;
    for (std::uint64_t ordinal = 1; ordinal <= 256; ++ordinal)
    {
        EntityId owner;
        if (entities.CreateFromDefinition(definitionId, catalog, owner, ordinal)
            != world::EntityCreateResult::Created) return false;
        for (const auto& component : definition->components)
        {
            if (components.Attach(owner, component, entities)
                != world::ComponentAttachResult::Attached) return false;
        }
        owners.push_back(owner);
    }
    const auto type = StableRelationTypeId("dillen.test.cow.link");
    world::RelationIndex relations;
    std::vector<RelationId> links;
    std::vector<RelationTypeId> auxiliaryTypes;
    for (std::size_t index = 0; index < owners.size(); ++index)
    {
        RelationId link;
        const auto auxiliary = StableRelationTypeId(
            "dillen.test.cow.link." + std::to_string(index));
        if (relations.Add(type, owners[index], owners[(index + 1) % owners.size()],
                entities, link) != world::RelationAddResult::Added) return false;
        links.push_back(link);
        if (relations.Add(auxiliary, owners[index], owners[(index + 2) % owners.size()],
                entities, link) != world::RelationAddResult::Added) return false;
        auxiliaryTypes.push_back(auxiliary);
    }
    const world::RelationIndex original = relations;
    world::RelationIndex addition = original;
    RelationId added;
    world::RelationRecord removedRecord;
    if (addition.Add(type, owners[0], owners[1], entities, added)
            != world::RelationAddResult::DuplicateRelation
        || addition.Remove({}, removedRecord) != world::RelationRemoveResult::RelationMissing
        || !addition.RemoveConnected({}).empty()
        || &addition.All() != &original.All()
        || addition.Add(type, owners[0], owners[3], entities, added)
            != world::RelationAddResult::Added
        || !Probe::Valid(addition.All())
        || Probe::SharedNodes(original.All(), addition.All()) < original.Size()
            - 3 * static_cast<std::size_t>(Probe::Height(original.All()))
        || &addition.FindByType(type) == &original.FindByType(type)
        || addition.FindByType(type).size() != owners.size() + 1
        || &addition.Outgoing(type, owners[0]) == &original.Outgoing(type, owners[0])
        || &addition.Incoming(type, owners[3]) == &original.Incoming(type, owners[3]))
        return false;
    for (const auto& entry : original.All())
    {
        if (addition.Find(entry.first) != &entry.second) return false;
    }
    for (std::size_t index = 0; index < owners.size(); ++index)
    {
        if (&addition.FindByType(auxiliaryTypes[index])
                != &original.FindByType(auxiliaryTypes[index])
            || (index != 0 && &addition.Outgoing(type, owners[index])
                != &original.Outgoing(type, owners[index]))
            || (index != 3 && &addition.Incoming(type, owners[index])
                != &original.Incoming(type, owners[index]))) return false;
    }
    world::RelationIndex removal = original;
    if (removal.Remove(links.front(), removedRecord) != world::RelationRemoveResult::Removed
        || removedRecord.id != links.front() || removal.Find(links.front()) != nullptr
        || !removal.Outgoing(type, owners[0]).empty()
        || !removal.Incoming(type, owners[1]).empty()
        || removal.FindByType(type).size() != owners.size() - 1
        || !Probe::Valid(removal.All())
        || Probe::SharedNodes(original.All(), removal.All()) < original.Size()
            - 3 * static_cast<std::size_t>(Probe::Height(original.All()))) return false;
    for (const auto& entry : original.All())
    {
        if (entry.first != links.front() && removal.Find(entry.first) != &entry.second)
            return false;
    }
    world::RelationIndex loop = original;
    RelationId self;
    if (loop.Add(type, owners.front(), owners.front(), entities, self)
        != world::RelationAddResult::Added) return false;
    const auto withLoop = loop.RemoveConnected(owners.front());
    if (withLoop.size() != 5 || loop.Find(self) || original.Find(self)
        || !loop.Incoming(type, owners.front()).empty()
        || !loop.Outgoing(type, owners.front()).empty()
        || std::count_if(withLoop.begin(), withLoop.end(), [self](const auto& record) {
            return record.id == self;
        }) != 1
        || !std::is_sorted(withLoop.begin(), withLoop.end(), [](const auto& lhs, const auto& rhs) {
            return lhs.id < rhs.id;
        })) return false;
    world::RelationIndex disconnected = original;
    const auto removed = disconnected.RemoveConnected(owners.front());
    std::vector<RelationId> expectedRemoved;
    for (const auto& entry : original.All())
    {
        if (entry.second.source == owners.front() || entry.second.target == owners.front())
        {
            expectedRemoved.push_back(entry.first);
            if (disconnected.Find(entry.first) != nullptr) return false;
        }
        else if (disconnected.Find(entry.first) != &entry.second) return false;
    }
    if (removed.size() != 4 || removed.size() != expectedRemoved.size()
        || !std::equal(removed.begin(), removed.end(), expectedRemoved.begin(),
            [](const auto& record, const auto id) { return record.id == id; })
        || !Probe::Valid(disconnected.All())
        || Probe::SharedNodes(original.All(), disconnected.All()) < original.Size()
            - removed.size() * 3 * static_cast<std::size_t>(Probe::Height(original.All())))
        return false;

    world::AuthoritativeWorld relationWorld(entities, components, original, {});
    runtime::KernelRuntime runtime(relationWorld, catalog);
    const auto snapshot = runtime.AcquireQuerySnapshot();
    WorldTransaction rejected;
    rejected.commands = {
        WorldCommand::AddRelation(type, owners[0], owners[3]),
        WorldCommand::AddRelation(type, owners[0], owners[1])
    };
    const auto failure = runtime.ApplyImmediate(rejected, 0);
    if (failure || failure.status != WorldTransactionStatus::RelationRejected
        || failure.commandIndex != 1 || !snapshot
        || &relationWorld.Relations().All() != &snapshot->Relations().All()
        || runtime.AcquireQuerySnapshot() != snapshot) return false;
    WorldTransaction commit;
    commit.commands.push_back(WorldCommand::AddRelation(type, owners[0], owners[3]));
    if (!runtime.ApplyImmediate(commit, 0)) return false;
    const auto published = runtime.AcquireQuerySnapshot();
    if (!published || &published->Relations().All() != &relationWorld.Relations().All()
        || snapshot->Relations().Size() != original.Size()
        || Probe::SharedNodes(snapshot->Relations().All(), published->Relations().All())
            < original.Size() - 3 * static_cast<std::size_t>(Probe::Height(original.All())))
        return false;
    addition.Clear();
    const world::RelationIndex empty = addition;
    addition.Clear();
    return addition.Empty() && &addition.All() == &empty.All()
        && addition.FindByType(type).empty() && addition.Outgoing(type, owners[0]).empty()
        && addition.Incoming(type, owners[3]).empty() && original.Size() == 512;
}

bool CheckMechanismMetadataSharing(
    const dillen::world::AuthoritativeWorld& source,
    const dillen::kernel::FrozenRuntimeCatalog& catalog,
    dillen::kernel::MechanismDefinitionId firstDefinition,
    dillen::kernel::MechanismDefinitionId secondDefinition,
    dillen::kernel::MechanismSpawnDefinitionId spawn,
    dillen::kernel::MechanismFieldSlotId field
)
{
    using namespace dillen;
    using namespace dillen::kernel;
    using Probe = OrderedSharedMapProbe;

    MechanismInstanceStore original;
    std::vector<MechanismInstanceId> instances;
    for (std::size_t index = 0; index < 512; ++index)
    {
        MechanismInstanceId instance;
        if (original.CreateFromDefinition(index % 2 == 0 ? firstDefinition : secondDefinition,
                catalog, 0, instance) != MechanismInstanceCreateResult::Created) return false;
        instances.push_back(instance);
    }
    const auto target = instances.front();
    const auto type = original.Find(target)->type;
    const auto initialValue = original.Find(target)->values[field.value];
    MechanismInstanceStore staged = original;
    MechanismInstanceId invalid;
    const auto noOp = staged.ApplyTransaction({MechanismCommand::SetField(
        target, field, initialValue)}, catalog, 0);
    const auto invalidValue = staged.ApplyTransaction({MechanismCommand::SetField(
        target, field, MechanismValue("invalid"))}, catalog, 0);
    const auto rejected = staged.ApplyTransaction({
        MechanismCommand::SetField(target, field, MechanismValue(std::int64_t{50})),
        MechanismCommand::SetField({}, field, MechanismValue(std::int64_t{50}))
    }, catalog, 0);
    if (!noOp || noOp.changedInstances != 0 || invalidValue || rejected
        || invalidValue.status != MechanismTransactionStatus::FieldValueInvalid
        || rejected.status != MechanismTransactionStatus::TargetMissing
        || rejected.commandIndex != 1
        || staged.CreateFromDefinition({}, catalog, 0, invalid)
            != MechanismInstanceCreateResult::DefinitionMissing
        || staged.CreateFromSpawn({}, catalog, 0, invalid)
            != MechanismInstanceCreateResult::SpawnMissing
        || &staged.All() != &original.All()) return false;

    const auto updated = staged.ApplyTransaction({
        MechanismCommand::SetField(target, field, MechanismValue(std::int64_t{100})),
        MechanismCommand::AddField(target, field, MechanismValue(std::int64_t{5}))
    }, catalog, 1);
    if (!updated || updated.changedInstances != 1 || updated.changes.size() != 2
        || staged.Find(target)->values[field.value] != MechanismValue(std::int64_t{105})
        || staged.Find(target)->updatedTick != 1
        || original.Find(target)->values[field.value] != initialValue
        || original.Find(target)->updatedTick != 0
        || staged.Find(target) == original.Find(target)
        || staged.Find(target)->values.data() == original.Find(target)->values.data()
        || Probe::SharedNodes(original.All(), staged.All())
            != original.Size() - Probe::PathLength(original.All(), target)
        || &staged.FindByDefinition(firstDefinition) != &original.FindByDefinition(firstDefinition)
        || &staged.FindByDefinition(secondDefinition) != &original.FindByDefinition(secondDefinition)
        || &staged.FindByType(type) != &original.FindByType(type)
        || !Probe::Valid(staged.All())) return false;
    for (const auto& entry : original.All())
    {
        if (entry.first != target && staged.Find(entry.first) != &entry.second) return false;
    }

    MechanismInstanceStore creation = original;
    MechanismInstanceId created;
    if (creation.CreateFromDefinition(firstDefinition, catalog, 0, created)
            != MechanismInstanceCreateResult::Created
        || creation.Find(created)->creationOrdinal != 256
        || &creation.FindByDefinition(secondDefinition) != &original.FindByDefinition(secondDefinition)
        || &creation.FindByDefinition(firstDefinition) == &original.FindByDefinition(firstDefinition)
        || Probe::SharedNodes(original.All(), creation.All()) < original.Size()
            - 3 * static_cast<std::size_t>(Probe::Height(original.All()))
        || !Probe::Valid(creation.All())) return false;
    for (const auto& entry : original.All())
    {
        if (creation.Find(entry.first) != &entry.second) return false;
    }
    MechanismInstanceStore spawnFork = original;
    MechanismInstanceId spawned;
    if (spawnFork.CreateFromSpawn(spawn, catalog, 0, spawned)
            != MechanismInstanceCreateResult::Created || spawned != created
        || original.Find(created) != nullptr || original.Size() != 512) return false;

    MechanismInstanceStore removal = original;
    const auto destroyed = removal.ApplyTransaction({
        MechanismCommand::TransitionLifecycle(target, MechanismLifecycleState::Completed),
        MechanismCommand::Destroy(target)
    }, catalog, 1);
    if (!destroyed || destroyed.changedInstances != 1 || destroyed.changes.size() != 2
        || removal.Find(target) != nullptr || removal.Size() != 511
        || original.Find(target)->lifecycle != MechanismLifecycleState::Created
        || &removal.FindByDefinition(secondDefinition) != &original.FindByDefinition(secondDefinition)
        || removal.FindByDefinition(firstDefinition).size() != 255
        || removal.FindByType(type).size() != 511
        || Probe::SharedNodes(original.All(), removal.All()) < original.Size()
            - 3 * static_cast<std::size_t>(Probe::Height(original.All()))
        || !Probe::Valid(removal.All())) return false;
    for (const auto& entry : original.All())
    {
        if (entry.first != target && removal.Find(entry.first) != &entry.second) return false;
    }
    MechanismInstanceStore single;
    MechanismInstanceId singleId;
    if (single.CreateFromDefinition(firstDefinition, catalog, 0, singleId)
            != MechanismInstanceCreateResult::Created
        || !single.ApplyTransaction({
            MechanismCommand::TransitionLifecycle(singleId, MechanismLifecycleState::Completed),
            MechanismCommand::Destroy(singleId)
        }, catalog, 0) || !single.Empty()) return false;
    MechanismInstanceStore retainedOrdinals = single;
    single.Clear();
    const MechanismInstanceStore empty = single;
    single.Clear();
    if (&single.All() != &empty.All()
        || single.CreateFromDefinition(firstDefinition, catalog, 0, created)
            != MechanismInstanceCreateResult::Created || created != singleId
        || retainedOrdinals.CreateFromDefinition(firstDefinition, catalog, 0, created)
            != MechanismInstanceCreateResult::Created
        || retainedOrdinals.Find(created)->creationOrdinal != 1) return false;

    world::AuthoritativeWorld mechanismWorld(source.Entities(), source.Components(), {}, original);
    runtime::KernelRuntime runtime(mechanismWorld, catalog);
    std::vector<runtime::WorldQuerySnapshotHandle> snapshots{runtime.AcquireQuerySnapshot()};
    for (std::size_t generation = 0; generation < 4; ++generation)
    {
        const auto instance = instances[generation * 101];
        const MechanismInstanceStore before = mechanismWorld.Mechanisms();
        WorldTransaction update;
        update.commands.push_back(WorldCommand::Mechanism(MechanismCommand::SetField(
            instance, field, MechanismValue(std::int64_t{10000}
                + static_cast<std::int64_t>(generation)))));
        if (!runtime.ApplyImmediate(update, 0)) return false;
        snapshots.push_back(runtime.AcquireQuerySnapshot());
        const auto& after = mechanismWorld.Mechanisms();
        if (!snapshots.back() || !snapshots[generation]
            || &after.All() != &snapshots.back()->Mechanisms().All()
            || Probe::Root(before.All()) != Probe::Root(snapshots[generation]->Mechanisms().All())
            || Probe::SharedNodes(before.All(), after.All())
                != before.Size() - Probe::PathLength(before.All(), instance)
            || &after.FindByDefinition(firstDefinition) != &before.FindByDefinition(firstDefinition)
            || &after.FindByDefinition(secondDefinition) != &before.FindByDefinition(secondDefinition)
            || &after.FindByType(type) != &before.FindByType(type)
            || !Probe::Valid(after.All())) return false;
        for (const auto& entry : before.All())
        {
            if (entry.first != instance && after.Find(entry.first) != &entry.second) return false;
        }
    }
    const auto* committed = &mechanismWorld.Mechanisms().All();
    WorldTransaction rollback;
    rollback.commands = {
        WorldCommand::Mechanism(MechanismCommand::SetField(
            target, field, MechanismValue(std::int64_t{20000}))),
        WorldCommand::Mechanism(MechanismCommand::SetField(
            {}, field, MechanismValue(std::int64_t{1})))
    };
    if (runtime.ApplyImmediate(rollback, 0) || &mechanismWorld.Mechanisms().All() != committed
        || runtime.AcquireQuerySnapshot() != snapshots.back()) return false;
    for (const auto& snapshot : snapshots)
    {
        if (!snapshot || !Probe::Valid(snapshot->Mechanisms().All())) return false;
    }
    return snapshots.front()->Mechanisms().Find(target)->values[field.value] == initialValue;
}

bool CheckDynamicEntityInstances(
    const dillen::kernel::FrozenRuntimeCatalog& catalog,
    dillen::kernel::EntityDefinitionId definition,
    dillen::kernel::EntityTypeId type,
    dillen::kernel::ComponentTypeId component,
    dillen::kernel::ComponentFieldSlotId field
)
{
    using namespace dillen;
    using namespace dillen::kernel;

    const std::uint64_t maximumOrdinal =
        std::numeric_limits<std::uint64_t>::max();
    world::EntityRegistry registry;
    EntityId created;
    if (registry.CreateFromDefinition(definition, catalog, created)
            != world::EntityCreateResult::Created
        || created != StableEntityId(definition)
        || registry.Find(created)->creationOrdinal != 0
        || registry.CreateFromDefinition(
            definition, catalog, created, maximumOrdinal)
            != world::EntityCreateResult::Created
        || created != StableEntityId(definition, maximumOrdinal)
        || registry.Find(created)->creationOrdinal != maximumOrdinal)
    {
        std::cerr << "Entity registry ordinal allocation failed\n";
        return false;
    }
    const world::EntityRegistry frozenRegistry = registry;
    if (registry.CreateFromDefinition(
            definition, catalog, created, maximumOrdinal)
            != world::EntityCreateResult::IdCollision
        || created
        || registry.CreateFromDefinition({}, catalog, created, 1)
            != world::EntityCreateResult::DefinitionMissing
        || created
        || registry.CreateFromDefinition(
            definition, FrozenRuntimeCatalog{}, created, 1)
            != world::EntityCreateResult::RuntimeCatalogNotFrozen
        || created)
    {
        std::cerr << "Entity registry collision or validation failed\n";
        return false;
    }
    world::EntityRecord removed;
    if (registry.Remove(StableEntityId(definition, maximumOrdinal), removed)
            != world::EntityRemoveResult::Removed
        || removed.creationOrdinal != maximumOrdinal
        || registry.FindByDefinition(definition).size() != 1
        || registry.FindByType(type).size() != 1
        || frozenRegistry.FindByDefinition(definition).size() != 2)
    {
        std::cerr << "Entity registry ordinal removal or COW failed\n";
        return false;
    }

    const EntityId singleton = StableEntityId(definition);
    const EntityId first = StableEntityId(definition, 1);
    const EntityId second = StableEntityId(definition, 2);
    const EntityId third = StableEntityId(definition, 3);
    const RelationTypeId relationType =
        StableRelationTypeId("dillen.test.dynamic_instances.link");
    world::AuthoritativeWorld world;
    runtime::KernelRuntime runtime(world, catalog);
    WorldTransaction instantiate;
    instantiate.commands = {
        WorldCommand::InstantiateEntity(definition, 2),
        WorldCommand::CreateEntity(definition),
        WorldCommand::InstantiateEntity(definition, 1),
        WorldCommand::SetComponentField(
            first, component, field, MechanismValue(std::int64_t{321})),
        WorldCommand::AddRelation(relationType, first, second)
    };
    const WorldTransactionResult committed = runtime.ApplyImmediate(instantiate, 0);
    std::vector<EntityId> expected{singleton, first, second};
    std::sort(expected.begin(), expected.end());
    if (!committed
        || committed.changes.size() != 8
        || world.Entities().FindByDefinition(definition) != expected
        || world.Entities().FindByType(type) != expected
        || world.Components().Size() != 3
        || world.Entities().Find(first)->creationOrdinal != 1
        || world.Entities().Find(second)->creationOrdinal != 2
        || world.Components().Find(first, component)->values[field.value]
            != MechanismValue(std::int64_t{321})
        || world.Components().Find(second, component)->values[field.value]
            != MechanismValue(std::int64_t{100})
        || world.Components().Find(singleton, component)->values[field.value]
            != MechanismValue(std::int64_t{100}))
    {
        std::cerr << "Dynamic entity instances or component isolation failed\n";
        return false;
    }
    const auto snapshot = runtime.AcquireQuerySnapshot();
    const std::uint64_t revision = world.Revision();
    WorldTransaction collision;
    collision.commands = {
        WorldCommand::SetComponentField(
            first, component, field, MechanismValue(std::int64_t{999})),
        WorldCommand::InstantiateEntity(definition, 3),
        WorldCommand::AddRelation(relationType, third, second),
        WorldCommand::InstantiateEntity(definition, 2)
    };
    const WorldTransactionResult rejected = runtime.ApplyImmediate(collision, 0);
    if (rejected.status != WorldTransactionStatus::EntityRejected
        || rejected.commandIndex != 3
        || rejected.subject != definition.value
        || !rejected.changes.empty()
        || world.Revision() != revision
        || world.Entities().FindByDefinition(definition) != expected
        || world.Entities().Find(third) != nullptr
        || world.Components().Size() != 3
        || world.Relations().Size() != 1
        || world.Components().Find(first, component)->values[field.value]
            != MechanismValue(std::int64_t{321}))
    {
        std::cerr << "Duplicate ordinal transaction did not roll back\n";
        return false;
    }
    if (runtime.ApplyImmediate({{WorldCommand::CreateEntity(definition)}}, 0)
            .status != WorldTransactionStatus::EntityRejected
        || runtime.ApplyImmediate(
            {{WorldCommand::InstantiateEntity(definition, 0)}}, 0)
            .status != WorldTransactionStatus::EntityRejected
        || !runtime.ApplyImmediate(
            {{WorldCommand::InstantiateEntity(definition, 3)}}, 0)
        || snapshot->Entities().FindByDefinition(definition) != expected
        || snapshot->Entities().Find(third) != nullptr)
    {
        std::cerr << "Singleton identity or failed ordinal reuse changed\n";
        return false;
    }

    world::WorldTransactionBatch batch(world, catalog, 0);
    if (!batch.Apply({{WorldCommand::InstantiateEntity(definition, 4)}})
        || batch.Apply({{
            WorldCommand::InstantiateEntity(definition, 5),
            WorldCommand::InstantiateEntity(definition, 4)}})
            .status != WorldTransactionStatus::EntityRejected
        || batch.IsOpen())
    {
        std::cerr << "Dynamic entity batch conflict was accepted\n";
        return false;
    }
    batch.Commit();
    if (world.Entities().Size() != 4
        || world.Components().Size() != 4
        || world.Entities().Find(StableEntityId(definition, 4)) != nullptr
        || world.Entities().Find(StableEntityId(definition, 5)) != nullptr
        || !runtime.ApplyImmediate({{WorldCommand::DestroyEntity(second)}}, 0)
        || world.Entities().Find(second) != nullptr
        || world.Components().Find(second, component) != nullptr
        || world.Relations().Size() != 0
        || world.Entities().Find(first)->creationOrdinal != 1
        || !runtime.ApplyImmediate(
            {{WorldCommand::InstantiateEntity(definition, 2)}}, 0))
    {
        std::cerr << "Dynamic entity batch rollback or destruction failed\n";
        return false;
    }
    return true;
}

}

bool SameTransactionWorld(
    const dillen::world::AuthoritativeWorld& first,
    const dillen::world::AuthoritativeWorld& second
)
{
    const auto sameMap = [](const auto& left, const auto& right, const auto& compare) {
        return left.size() == right.size()
            && std::equal(left.begin(), left.end(), right.begin(),
                [&](const auto& leftEntry, const auto& rightEntry) {
                    return leftEntry.first == rightEntry.first
                        && compare(leftEntry.second, rightEntry.second);
                });
    };
    if (first.Tick() != second.Tick() || first.Revision() != second.Revision()
        || first.AlgorithmEvents().NextSequence() != second.AlgorithmEvents().NextSequence()
        || !sameMap(first.Entities().All(), second.Entities().All(),
            [](const auto& left, const auto& right) {
                return std::tie(left.id, left.definition, left.type, left.creationOrdinal)
                    == std::tie(right.id, right.definition, right.type, right.creationOrdinal);
            })
        || !sameMap(first.Components().All(), second.Components().All(),
            [](const auto& left, const auto& right) {
                return std::tie(left.owner, left.type, left.schemaVersion)
                        == std::tie(right.owner, right.type, right.schemaVersion)
                    && left.values.size() == right.values.size()
                    && std::equal(left.values.begin(), left.values.end(), right.values.begin());
            })
        || !sameMap(first.Relations().All(), second.Relations().All(),
            [](const auto& left, const auto& right) {
                return std::tie(left.id, left.type, left.source, left.target)
                    == std::tie(right.id, right.type, right.source, right.target);
            })
        || !sameMap(first.Mechanisms().All(), second.Mechanisms().All(),
            [](const auto& left, const auto& right) {
                return std::tie(left.id, left.definition, left.type, left.schemaVersion,
                           left.algorithm, left.algorithmVersion, left.creationOrdinal,
                           left.lifecycle, left.values, left.roles, left.algorithmState,
                           left.algorithmContinuations, left.algorithmInitialized,
                           left.algorithmFault, left.createdTick, left.updatedTick)
                    == std::tie(right.id, right.definition, right.type, right.schemaVersion,
                           right.algorithm, right.algorithmVersion, right.creationOrdinal,
                           right.lifecycle, right.values, right.roles, right.algorithmState,
                           right.algorithmContinuations, right.algorithmInitialized,
                           right.algorithmFault, right.createdTick, right.updatedTick);
            })
        || !sameMap(first.RngStreams().All(), second.RngStreams().All(),
            [](const auto& left, const auto& right) {
                return std::tie(left.id, left.seed, left.drawCount)
                    == std::tie(right.id, right.seed, right.drawCount);
            })) return false;
    const auto& leftEvents = first.AlgorithmEvents().Pending();
    const auto& rightEvents = second.AlgorithmEvents().Pending();
    return leftEvents.size() == rightEvents.size()
        && std::equal(leftEvents.begin(), leftEvents.end(), rightEvents.begin(),
            [](const auto& left, const auto& right) {
                return std::tie(left.sequence, left.type, left.target, left.dueTick,
                           left.priority, left.payload)
                    == std::tie(right.sequence, right.type, right.target, right.dueTick,
                           right.priority, right.payload);
            });
}

bool CheckStagedTransactions(
    const dillen::kernel::FrozenRuntimeCatalog& catalog,
    dillen::kernel::EntityDefinitionId firstDefinition,
    dillen::kernel::EntityDefinitionId secondDefinition,
    dillen::kernel::ComponentTypeId component,
    dillen::kernel::MechanismSpawnDefinitionId spawn,
    dillen::kernel::MechanismDefinitionId mechanismDefinition,
    dillen::kernel::MechanismFieldSlotId mechanismField
)
{
    using namespace dillen;
    using namespace dillen::kernel;
    static_assert(std::is_trivially_copyable_v<world::StagedWorldTransactionResult>);
    static_assert(!std::is_convertible_v<world::StagedWorldTransactionResult,
        WorldTransactionResult>);
    const auto listField = catalog.ResolveComponentFieldSlot(component, 1, "payload_list");
    const auto objectField = catalog.ResolveComponentFieldSlot(component, 1, "payload_object");
    if (!listField || !objectField) return false;
    const EntityId first = StableEntityId(firstDefinition);
    const EntityId second = StableEntityId(secondDefinition);
    const auto instance = StableMechanismInstanceId(mechanismDefinition, 0);
    const auto stream = StableRngStreamId("dillen.test.staged.rng");
    const auto event = StableAlgorithmEventTypeId("dillen.test.staged.event");
    const auto relationType = StableRelationTypeId("dillen.test.staged.link");
    const world::WorldTransactionExecutor executor;
    world::AuthoritativeWorld committed;
    world::AuthoritativeWorld staged;
    WorldTransaction setup{{WorldCommand::CreateEntity(firstDefinition),
        WorldCommand::CreateEntity(secondDefinition), WorldCommand::SpawnMechanism(spawn),
        WorldCommand::CreateRngStream(stream, 1234)}};
    const auto initialized = executor.Apply(committed, setup, catalog, 0);
    const auto stagedInitialized = executor.ApplyStaged(staged, setup, catalog, 0);
    if (!initialized || !stagedInitialized || initialized.changes.size() != 6
        || stagedInitialized.commandIndex != setup.commands.size()
        || stagedInitialized.mechanism.changedInstances != 1
        || !SameTransactionWorld(committed, staged)) return false;
    const auto before = staged;
    world::AuthoritativeWorld batched = staged;
    MechanismValue::List list;
    MechanismValue::Object object;
    WorldTransaction writes;
    constexpr std::size_t writePairs = 64;
    for (std::size_t index = 0; index < writePairs; ++index)
    {
        list.emplace_back(static_cast<std::int64_t>(index));
        object.emplace("entry." + std::to_string(index), MechanismValue(list));
        writes.commands.push_back(WorldCommand::SetComponentField(
            first, component, *listField, MechanismValue(list)));
        writes.commands.push_back(WorldCommand::SetComponentField(
            first, component, *objectField, MechanismValue(object)));
    }
    writes.commands.push_back(WorldCommand::Mechanism(MechanismCommand::SetField(
        instance, mechanismField, MechanismValue(std::int64_t{41}))));
    writes.commands.push_back(WorldCommand::AddRelation(relationType, first, second));
    writes.commands.push_back(WorldCommand::AdvanceRngStream(stream, 0, 3));
    writes.commands.push_back(WorldCommand::ScheduleEvent(event, instance, 10, 2,
        MechanismValue(object)));
    writes.commands.push_back(WorldCommand::InstantiateEntity(firstDefinition, 9));
    const auto checkFullChanges = [&](const WorldTransactionResult& result) {
        if (!result || result.commandIndex != writes.commands.size()
            || result.changes.size() != writes.commands.size() + 1
            || result.mechanism.changes.size() != 1) return false;
        for (std::size_t index = 0; index < writePairs * 2; ++index)
        {
            const auto* change = std::get_if<ComponentFieldChange>(&result.changes[index]);
            const auto& command = std::get<ComponentSetFieldCommand>(writes.commands[index].payload);
            const MechanismValue previous = index < 2
                ? before.Components().Find(first, component)->values[command.field.value]
                : std::get<ComponentSetFieldCommand>(writes.commands[index - 2].payload).value.Read();
            if (change == nullptr || change->owner != first || change->component != component
                || change->field != command.field || change->previousValue != previous
                || change->currentValue != command.value) return false;
        }
        const auto* mechanismChange = std::get_if<MechanismFieldChange>(
            &result.mechanism.changes.front());
        const auto* worldMechanismChange = std::get_if<MechanismFieldChange>(
            &result.changes[writePairs * 2]);
        const auto* scheduled = std::get_if<ScheduledEventAddedChange>(
            &result.changes[writePairs * 2 + 3]);
        return mechanismChange != nullptr && worldMechanismChange != nullptr
            && mechanismChange->previousValue == MechanismValue(std::int64_t{3})
            && mechanismChange->currentValue == MechanismValue(std::int64_t{41})
            && worldMechanismChange->previousValue == mechanismChange->previousValue
            && worldMechanismChange->currentValue == mechanismChange->currentValue
            && scheduled != nullptr && scheduled->event.sequence == 1
            && scheduled->event.payload == MechanismValue(object);
    };
    std::vector<WorldCommand> journal{WorldCommand::CreateEntity({})};
    journal.insert(journal.end(), writes.commands.begin(), writes.commands.end());
    journal.push_back(WorldCommand::CreateEntity({}));
    const auto fullResult = executor.Apply(committed, writes, catalog, 5);
    const auto stagedResult = executor.ApplyStaged(staged, journal, 1,
        writes.commands.size(), catalog, 5);
    world::WorldTransactionBatch batch(batched, catalog, 5);
    const auto batchResult = batch.Apply(writes);
    if (!checkFullChanges(fullResult) || !checkFullChanges(batchResult)
        || !stagedResult || stagedResult.commandIndex != fullResult.commandIndex
        || stagedResult.mechanism.changedInstances != fullResult.mechanism.changedInstances
        || !SameTransactionWorld(committed, staged)
        || !SameTransactionWorld(batched, before)) return false;
    batch.Commit();
    if (!SameTransactionWorld(batched, committed)
        || before.Entities().Find(StableEntityId(firstDefinition, 9)) != nullptr
        || before.RngStreams().Find(stream)->drawCount != 0
        || !before.AlgorithmEvents().Empty()
        || before.Components().Find(first, component)->values[listField->value]
            != MechanismValue(MechanismValue::List{})) return false;

    world::ComponentStore captured = staged.Components();
    world::ComponentStore uncaptured = staged.Components();
    const auto* unchangedMap = &uncaptured.All();
    MechanismValue previous("sentinel");
    if (uncaptured.SetField(first, component, *objectField, MechanismValue(object),
            staged.Entities(), catalog, previous, false) != world::ComponentFieldSetResult::Unchanged
        || previous.Kind() != MechanismValueKind::Null || &uncaptured.All() != unchangedMap
        || uncaptured.SetField(first, component, *objectField, MechanismValue(std::int64_t{1}),
            staged.Entities(), catalog, previous, false) != world::ComponentFieldSetResult::InvalidValue
        || previous.Kind() != MechanismValueKind::Null || &uncaptured.All() != unchangedMap
        || uncaptured.SetField(first, component, *objectField, MechanismValue(MechanismValue::Object{}),
            staged.Entities(), catalog, previous, false) != world::ComponentFieldSetResult::Updated
        || previous.Kind() != MechanismValueKind::Null
        || captured.SetField(first, component, *objectField, MechanismValue(object),
            staged.Entities(), catalog, previous) != world::ComponentFieldSetResult::Unchanged
        || previous != MechanismValue(object)
        || captured.SetField(first, component, *objectField, MechanismValue(MechanismValue::Object{}),
            staged.Entities(), catalog, previous) != world::ComponentFieldSetResult::Updated
        || previous != MechanismValue(object)
        || staged.Components().Find(first, component)->values[objectField->value]
            != MechanismValue(object)) return false;

    const std::vector<WorldCommand> invalidCommands{
        WorldCommand::SetComponentField(first, component, *listField, MechanismValue("invalid")),
        WorldCommand::SetComponentField(first, component, {}, MechanismValue(list)),
        WorldCommand::AddRelation(relationType, first, {}),
        WorldCommand::Mechanism(MechanismCommand::SetField(instance, {}, MechanismValue(std::int64_t{1}))),
        WorldCommand::AdvanceRngStream(stream, 0, 1),
        WorldCommand::ScheduleEvent(event, instance, 5, 0, MechanismValue(object)),
        WorldCommand::DestroyEntity(first),
        WorldCommand::CreateEntity({})
    };
    const auto preserved = staged;
    const std::uint64_t nextSequence = staged.AlgorithmEvents().NextSequence();
    WorldTransaction prefix{{WorldCommand::AdvanceRngStream(stream, 3, 2),
        WorldCommand::ScheduleEvent(event, instance, 11, -1, MechanismValue(object)),
        WorldCommand::InstantiateEntity(firstDefinition, 11), WorldCommand::SpawnMechanism(spawn),
        WorldCommand::SetComponentField(first, component, *listField, MechanismValue(MechanismValue::List{}))}};
    for (const auto& invalid : invalidCommands)
    {
        auto rejected = prefix;
        rejected.commands.push_back(invalid);
        std::vector<WorldCommand> rejectedJournal{WorldCommand::CreateEntity({})};
        rejectedJournal.insert(rejectedJournal.end(), rejected.commands.begin(), rejected.commands.end());
        rejectedJournal.push_back(WorldCommand::CreateEntity({}));
        const auto fullFailure = executor.Apply(committed, rejected, catalog, 5);
        const auto stagedFailure = executor.ApplyStaged(staged, rejectedJournal,
            1, rejected.commands.size(), catalog, 5);
        world::WorldTransactionBatch rejectedBatch(batched, catalog, 5);
        const auto batchFailure = rejectedBatch.Apply(rejected);
        rejectedBatch.Commit();
        if (fullFailure || stagedFailure || !fullFailure.changes.empty()
            || batchFailure || rejectedBatch.IsOpen()
            || batchFailure.status != fullFailure.status
            || batchFailure.commandIndex != fullFailure.commandIndex
            || fullFailure.commandIndex != prefix.commands.size()
            || fullFailure.status != stagedFailure.status
            || fullFailure.commandIndex != stagedFailure.commandIndex
            || fullFailure.subject != stagedFailure.subject
            || fullFailure.mechanism.status != stagedFailure.mechanism.status
            || fullFailure.mechanism.commandIndex != stagedFailure.mechanism.commandIndex
            || fullFailure.mechanism.target != stagedFailure.mechanism.target
            || fullFailure.mechanism.changedInstances != stagedFailure.mechanism.changedInstances
            || !SameTransactionWorld(committed, preserved)
            || !SameTransactionWorld(staged, preserved)
            || !SameTransactionWorld(batched, preserved)
            || &staged.Components().All() != &preserved.Components().All()
            || &staged.Mechanisms().All() != &preserved.Mechanisms().All()
            || &staged.RngStreams().All() != &preserved.RngStreams().All()
            || &staged.AlgorithmEvents().Pending() != &preserved.AlgorithmEvents().Pending()) return false;
    }
    if (!executor.Apply(committed, prefix, catalog, 5)
        || !executor.ApplyStaged(staged, prefix, catalog, 5)
        || !SameTransactionWorld(committed, staged)
        || staged.RngStreams().Find(stream)->drawCount != 5
        || staged.AlgorithmEvents().NextSequence() != nextSequence + 1
        || staged.Entities().Find(StableEntityId(firstDefinition, 11)) == nullptr
        || staged.Mechanisms().Find(StableMechanismInstanceId(mechanismDefinition, 1)) == nullptr
        || staged.Mechanisms().Find(StableMechanismInstanceId(mechanismDefinition, 2)) != nullptr)
        return false;

    WorldTransaction unchanged{{WorldCommand::SetComponentField(first, component, *objectField,
        MechanismValue(object))}};
    const auto* noOpMap = &staged.Components().All();
    const auto noOp = executor.Apply(committed, unchanged, catalog, 5);
    const auto stagedNoOp = executor.ApplyStaged(staged, unchanged, catalog, 5);
    if (!noOp || noOp.Changed() || !stagedNoOp
        || &staged.Components().All() != noOpMap
        || !SameTransactionWorld(committed, staged)) return false;
    WorldTransaction cleanup{{WorldCommand::CancelEvent(1),
        WorldCommand::Mechanism(MechanismCommand::TransitionLifecycle(instance,
            MechanismLifecycleState::Completed)),
        WorldCommand::Mechanism(MechanismCommand::Destroy(instance)),
        WorldCommand::DestroyEntity(second)}};
    const auto cleaned = executor.Apply(committed, cleanup, catalog, 5);
    const auto stagedCleaned = executor.ApplyStaged(staged, cleanup, catalog, 5);
    if (!cleaned || !stagedCleaned || !SameTransactionWorld(committed, staged)
        || !staged.AlgorithmEvents().Empty() || !staged.Relations().Empty()
        || preserved.AlgorithmEvents().Size() != 1 || preserved.Entities().Find(second) == nullptr)
        return false;
    const auto finalSnapshot = staged;
    const auto emptyRange = executor.ApplyStaged(staged, journal, journal.size(), 0, catalog, 5);
    if (!emptyRange || emptyRange.commandIndex != 0
        || !SameTransactionWorld(staged, finalSnapshot)) return false;
    const std::vector<std::pair<std::size_t, std::size_t>> invalidRanges{
        {journal.size() + 1, 0}, {journal.size(), 1},
        {1, std::numeric_limits<std::size_t>::max()}
    };
    for (const auto& range : invalidRanges)
    {
        bool rejected = false;
        try
        {
            executor.ApplyStaged(staged, journal, range.first, range.second, catalog, 5);
        }
        catch (const std::out_of_range&)
        {
            rejected = true;
        }
        if (!rejected || !SameTransactionWorld(staged, finalSnapshot)) return false;
    }
    const auto unfrozen = executor.ApplyStaged(staged, unchanged, FrozenRuntimeCatalog{}, 5);
    if (unfrozen.status != WorldTransactionStatus::RuntimeCatalogNotFrozen
        || unfrozen.commandIndex != 0 || !SameTransactionWorld(staged, finalSnapshot)) return false;
    world::AuthoritativeWorld future(staged.Entities(), staged.Components(), staged.Relations(),
        staged.Mechanisms(), staged.AlgorithmEvents(), staged.RngStreams(), 7, 13);
    const auto futureSnapshot = future;
    const auto regression = executor.ApplyStaged(future, unchanged, catalog, 6);
    return regression.status == WorldTransactionStatus::TickRegression
        && regression.commandIndex == 0 && SameTransactionWorld(future, futureSnapshot);
}

bool CheckWorldMemoryMeasurement(
    const dillen::kernel::FrozenRuntimeCatalog& catalog,
    dillen::kernel::EntityId first,
    dillen::kernel::EntityId second,
    dillen::kernel::ComponentTypeId component,
    dillen::kernel::MechanismDefinitionId mechanismDefinition
)
{
    using namespace dillen;
    using namespace dillen::kernel;
    const auto fail = [](int line) { std::cerr << "World memory check failed at " << line << '\n'; return false; };
    OrderedSharedMap<int, CopyCountedValue> map;
    for (int index = 0; index < 32; ++index)
        map.emplace(index, CopyCountedValue(index));
    const auto copies = CopyCountedValue::copies;
    const auto* root = OrderedSharedMapProbe::Root(map);
    std::size_t visited = 0;
    bool exclusive = true;
    map.InspectStorage([&](const auto& entry, const SharedMapStorageEntry& storage) {
        exclusive = exclusive && !storage.nodeShared && !storage.entryShared
            && storage.nodeBytes > 0 && storage.entryBytes == sizeof(entry)
            && entry.first == entry.second.value;
        ++visited;
    });
    if (!exclusive || visited != map.size() || CopyCountedValue::copies != copies
        || OrderedSharedMapProbe::Root(map) != root) return fail(__LINE__);
    auto sharedMap = map;
    bool shared = true;
    sharedMap.InspectStorage([&](const auto&, const SharedMapStorageEntry& storage) {
        shared = shared && storage.nodeShared && storage.entryShared;
    });
    if (!shared || CopyCountedValue::copies != copies) return fail(__LINE__);
    sharedMap.at(0).value = 99;
    std::size_t sharedNodes = 0;
    std::size_t exclusiveNodes = 0;
    sharedMap.InspectStorage([&](const auto&, const SharedMapStorageEntry& storage) {
        ++(storage.nodeShared ? sharedNodes : exclusiveNodes);
    });
    if (sharedNodes == 0 || exclusiveNodes == 0
        || sharedNodes + exclusiveNodes != map.size()
        || map.get(0)->value != 0) return fail(__LINE__);

    world::AuthoritativeWorld measured;
    world::InitialWorldBuildReport buildReport;
    if (!world::InitialWorldBuilder{}.Build(catalog, measured, buildReport)) return fail(__LINE__);
    const auto& cachedValues = measured.Components().Find(first, component)->values.Read();
    const auto evictedValueCount = cachedValues.size();
    std::size_t evictedTextCharacters = 0;
    for (const auto& value : cachedValues)
        if (const auto* text = std::get_if<std::string>(&value.data))
            evictedTextCharacters += text->size();
    const auto base = world::MeasureWorldMemory(measured);
    if (base.worldObjectBytes != sizeof(measured)
        || base.components.EstimatedBytes().shared == 0
        || base.entities.records != measured.Entities().Size()
        || base.components.records != measured.Components().Size()
        || base.mechanisms.records != measured.Mechanisms().Size()
        || base.TotalEstimatedBytes() <= sizeof(measured)) return fail(__LINE__);

    const auto listField = catalog.ResolveComponentFieldSlot(component, 1, "payload_list");
    const auto objectField = catalog.ResolveComponentFieldSlot(component, 1, "payload_object");
    const auto population = catalog.ResolveComponentFieldSlot(component, 1, "population");
    if (!listField || !objectField || !population) return fail(__LINE__);
    MechanismValue::List list;
    list.reserve(256);
    list.resize(128, MechanismValue(std::int64_t{7}));
    MechanismValue::List nested;
    nested.reserve(96);
    nested.resize(64, MechanismValue(std::int64_t{9}));
    MechanismValue::Object object;
    object.emplace("nested", MechanismValue(std::move(nested)));
    object.emplace("long", MechanismValue(std::string(192, 'q')));
    const auto instance = StableMechanismInstanceId(mechanismDefinition, 0);
    const world::WorldTransactionExecutor executor;
    {
        const WorldTransaction writes{{
            WorldCommand::SetComponentField(first, component, *listField, MechanismValue(std::move(list))),
            WorldCommand::SetComponentField(first, component, *objectField, MechanismValue(std::move(object))),
            WorldCommand::AddRelation(StableRelationTypeId("dillen.test.memory.link"), first, second),
            WorldCommand::CreateRngStream(StableRngStreamId("dillen.test.memory.rng"), 1234),
            WorldCommand::ScheduleEvent(StableAlgorithmEventTypeId("dillen.test.memory.event"),
                instance, 10, 0, MechanismValue(std::string(128, 'p')))
        }};
        if (!executor.ApplyStaged(measured, writes, catalog, 0)) return fail(__LINE__);
    }
    const auto* record = measured.Components().Find(first, component);
    if (record == nullptr) return fail(__LINE__);
    const auto* values = record->values.StorageIdentity();
    const auto loaded = world::MeasureWorldMemory(measured);
    if (loaded.components.EstimatedBytes().shared == 0
        || loaded.components.listElements != base.components.listElements + 192
        || loaded.components.objectMembers != base.components.objectMembers + 2
        || loaded.components.valueCount != base.components.valueCount + 194 - evictedValueCount
        || loaded.components.textCharacters != base.components.textCharacters + 202 - evictedTextCharacters
        || loaded.components.valueCapacityBytes.Total() < base.components.valueCapacityBytes.Total()
            + 192 * sizeof(MechanismValue)
        || loaded.components.objectEntryBytes.Total() != base.components.objectEntryBytes.Total()
            + 2 * sizeof(MechanismValue::Object::value_type)
        || loaded.components.stringCapacityBytes.Total() < 193
        || loaded.relations.records != 1 || loaded.rngStreams.records != 1
        || loaded.algorithmEvents.records != 1 || loaded.algorithmEvents.textCharacters != 128)
        return fail(__LINE__);
    for (int repeat = 0; repeat < 3; ++repeat)
    {
        const auto repeated = world::MeasureWorldMemory(measured);
        if (repeated.TotalEstimatedBytes() != loaded.TotalEstimatedBytes()
            || repeated.EstimatedStorageBytes().exclusive != loaded.EstimatedStorageBytes().exclusive
            || measured.Components().Find(first, component) != record
            || record->values.StorageIdentity() != values) return fail(__LINE__);
    }
    {
        const auto snapshot = measured;
        const auto sharedReport = world::MeasureWorldMemory(measured);
        const auto snapshotReport = world::MeasureWorldMemory(snapshot);
        if (sharedReport.EstimatedStorageBytes().exclusive != 0
            || sharedReport.EstimatedStorageBytes().shared != loaded.EstimatedStorageBytes().Total()
            || snapshotReport.TotalEstimatedBytes() != loaded.TotalEstimatedBytes()) return fail(__LINE__);
    }
    if (world::MeasureWorldMemory(measured).EstimatedStorageBytes().shared
        != loaded.EstimatedStorageBytes().shared) return fail(__LINE__);
    const auto snapshot = measured;
    const WorldTransaction update{{WorldCommand::SetComponentField(
        first, component, *population, MechanismValue(std::int64_t{101}))}};
    if (!executor.ApplyStaged(measured, update, catalog, 0)) return fail(__LINE__);
    const auto detached = world::MeasureWorldMemory(measured);
    if (detached.components.EstimatedBytes().exclusive == 0
        || detached.components.EstimatedBytes().shared == 0
        || detached.entities.EstimatedBytes().exclusive != 0
        || snapshot.Components().Find(first, component)->values[population->value]
            != MechanismValue(std::int64_t{100})) return fail(__LINE__);
    const auto beforeFailure = measured;
    const WorldTransaction invalid{{
        WorldCommand::SetComponentField(first, component, *population, MechanismValue(std::int64_t{102})),
        WorldCommand::SetComponentField(first, component, ComponentFieldSlotId{9999}, MechanismValue(std::int64_t{1}))
    }};
    const auto beforeFailureMemory = world::MeasureWorldMemory(measured);
    if (executor.ApplyStaged(measured, invalid, catalog, 0)
        || !SameTransactionWorld(measured, beforeFailure)
        || world::MeasureWorldMemory(measured).TotalEstimatedBytes()
            != beforeFailureMemory.TotalEstimatedBytes()) return fail(__LINE__);
    const auto* componentBeforeBuildFailure = measured.Components().Find(first, component);
    if (world::InitialWorldBuilder{}.Build(FrozenRuntimeCatalog{}, measured, buildReport)
        || measured.Components().Find(first, component) != componentBeforeBuildFailure
        || !SameTransactionWorld(measured, beforeFailure)) return fail(__LINE__);
    return true;
}

bool CheckCatalogSharedWorldValues()
{
    using namespace dillen;
    using namespace dillen::kernel;
    const auto type = StableEntityTypeId("dillen.test.shared_world.entity");
    const auto component = StableComponentTypeId("dillen.test.shared_world.component");
    const auto firstDefinition = StableEntityDefinitionId(type, "first");
    const auto secondDefinition = StableEntityDefinitionId(type, "second");
    const auto first = StableEntityId(firstDefinition);
    const auto second = StableEntityId(secondDefinition);
    const auto compile = [&](FrozenRuntimeCatalog& output) {
        ComponentSchema schema;
        schema.type = component;
        schema.canonicalName = "dillen.test.shared_world.component";
        schema.version = 1;
        MechanismFieldSchema counter;
        counter.name = "counter";
        counter.kind = MechanismValueKind::Integer;
        counter.defaultValue = MechanismValue(std::int64_t{7});
        schema.fields.push_back(counter);
        MechanismFieldSchema payload;
        payload.name = "payload";
        payload.kind = MechanismValueKind::Object;
        payload.defaultValue = MechanismValue(MechanismValue::Object{{"nested",
            MechanismValue(MechanismValue::List{MechanismValue(std::int64_t{1}),
                MechanismValue(std::int64_t{2})})}});
        schema.fields.push_back(payload);
        MechanismFieldSchema empty;
        empty.name = "empty";
        empty.kind = MechanismValueKind::Object;
        empty.defaultValue = MechanismValue(MechanismValue::Object{});
        schema.fields.push_back(empty);
        ComponentSchemaRegistry components;
        if (components.Register(std::move(schema)) != ComponentSchemaRegisterResult::Added) return false;
        components.Freeze();
        EntityDefinitionRegistry definitions;
        for (const char* name : {"first", "second"})
        {
            EntityDefinition definition;
            definition.type = type;
            definition.canonicalName = name;
            definition.id = StableEntityDefinitionId(type, name);
            definition.components.push_back({component, 1, {}});
            definition.source.sourceName = "entity_world_slice_probe.shared_values";
            if (definitions.Declare(std::move(definition), components)
                != EntityDefinitionDeclareResult::Added) return false;
        }
        definitions.Freeze();
        MechanismSchemaRegistry schemas;
        schemas.Freeze();
        AlgorithmRegistry algorithms;
        algorithms.Freeze();
        MechanismDefinitionRegistry mechanisms;
        mechanisms.Freeze();
        MechanismSpawnDefinitionRegistry spawns;
        spawns.Freeze();
        RuntimeCapabilityContractRegistry capabilities;
        capabilities.Freeze();
        PackageManifestRegistry manifests;
        manifests.Freeze();
        RulesetDefinition ruleset;
        ruleset.canonicalName = "dillen.test.shared_world";
        ruleset.id = StableRulesetId(ruleset.canonicalName);
        ruleset.version = 1;
        ruleset.requiredComponents.push_back({component, 1});
        ruleset.requiredEntityDefinitions = {firstDefinition, secondDefinition};
        PackageLock lock;
        PackageLockReport lockReport;
        if (!PackageLockBuilder{}.Resolve(manifests, ruleset, lock, lockReport)) return false;
        RuntimeCompileReport report;
        return RuntimeCompiler{}.Compile(ruleset, lock, schemas, components, algorithms,
            mechanisms, definitions, spawns, capabilities, output, report);
    };
    world::AuthoritativeWorld retainedWorld;
    ComponentFieldSlotId counterSlot;
    ComponentFieldSlotId payloadSlot;
    const void* initialIdentity = nullptr;
    {
        FrozenRuntimeCatalog owner;
        if (!compile(owner)) return false;
        counterSlot = *owner.ResolveComponentFieldSlot(component, 1, "counter");
        payloadSlot = *owner.ResolveComponentFieldSlot(component, 1, "payload");
        world::InitialWorldBuildReport report;
        if (!world::InitialWorldBuilder{}.Build(owner, retainedWorld, report)) return false;
        const auto& initial = owner.FindEntityDefinition(firstDefinition)->components.front().initialValues;
        initialIdentity = initial.StorageIdentity();
        if (initialIdentity == nullptr
            || owner.FindEntityDefinition(secondDefinition)->components.front().initialValues.StorageIdentity()
                != initialIdentity
            || retainedWorld.Components().Find(first, component)->values.StorageIdentity() != initialIdentity
            || retainedWorld.Components().Find(second, component)->values.StorageIdentity() != initialIdentity)
            return false;
    }
    const auto* firstRecord = retainedWorld.Components().Find(first, component);
    if (firstRecord == nullptr || firstRecord->values.StorageIdentity() != initialIdentity
        || firstRecord->values[counterSlot.value] != MechanismValue(std::int64_t{7})
        || firstRecord->values.StorageUseCount() != 2) return false;
    const auto before = world::MeasureWorldMemory(retainedWorld);
    const auto breakdown = world::MeasureWorldComponentMemory(retainedWorld.Components());
    if (before.components.records != 2 || before.components.valueStorageReferences != 2
        || before.components.uniqueValueStorages != 1 || before.components.repeatedValueStorageReferences != 1
        || before.components.logicalValueSlots != 6 || breakdown.types.size() != 1
        || breakdown.types.front().type != component) return false;
    const auto perType = breakdown.types.front().memory.EstimatedBytes();
    const auto remainder = breakdown.unattributed.EstimatedBytes();
    if (perType.exclusive + remainder.exclusive != before.components.EstimatedBytes().exclusive
        || perType.shared + remainder.shared != before.components.EstimatedBytes().shared
        || breakdown.types.front().memory.uniqueValueStorages != 1
        || breakdown.types.front().memory.repeatedValueStorageReferences != 1) return false;

    FrozenRuntimeCatalog validator;
    if (!compile(validator)
        || validator.FindEntityDefinition(firstDefinition)->components.front().initialValues.StorageIdentity()
            == initialIdentity) return false;
    const auto snapshot = retainedWorld;
    const world::WorldTransactionExecutor executor;
    const auto unchanged = executor.ApplyStaged(retainedWorld,
        WorldTransaction{{WorldCommand::SetComponentField(first, component, counterSlot,
            MechanismValue(std::int64_t{7}))}}, validator, 0);
    if (!unchanged || retainedWorld.Components().Find(first, component)->values.StorageIdentity()
        != initialIdentity) return false;
    const auto updated = executor.ApplyStaged(retainedWorld,
        WorldTransaction{{WorldCommand::SetComponentField(first, component, counterSlot,
            MechanismValue(std::int64_t{8}))}}, validator, 0);
    const auto* changed = retainedWorld.Components().Find(first, component);
    if (!updated || changed->values.StorageIdentity() == initialIdentity
        || changed->values[counterSlot.value] != MechanismValue(std::int64_t{8})
        || retainedWorld.Components().Find(second, component)->values.StorageIdentity() != initialIdentity
        || snapshot.Components().Find(first, component)->values[counterSlot.value] != MechanismValue(std::int64_t{7})
        || validator.FindEntityDefinition(firstDefinition)->components.front().initialValues[counterSlot.value]
            != MechanismValue(std::int64_t{7})) return false;
    MechanismValue::Object changedPayload{{"nested", MechanismValue(MechanismValue::List{
        MechanismValue(std::int64_t{9})})}};
    if (!executor.ApplyStaged(retainedWorld,
            WorldTransaction{{WorldCommand::SetComponentField(first, component, payloadSlot,
                MechanismValue(std::move(changedPayload)))}}, validator, 0)
        || retainedWorld.Components().Find(second, component)->values[payloadSlot.value]
            != snapshot.Components().Find(first, component)->values[payloadSlot.value]) return false;
    const auto after = world::MeasureWorldMemory(retainedWorld);
    if (after.components.uniqueValueStorages != 2 || after.components.repeatedValueStorageReferences != 0
        || after.components.logicalValueSlots != before.components.logicalValueSlots) return false;
    const auto failureSnapshot = retainedWorld;
    const WorldTransaction rejected{{
        WorldCommand::SetComponentField(first, component, counterSlot, MechanismValue(std::int64_t{99})),
        WorldCommand::SetComponentField(second, component, ComponentFieldSlotId{9999}, MechanismValue(std::int64_t{1}))
    }};
    if (executor.ApplyStaged(retainedWorld, rejected, validator, 0)
        || !SameTransactionWorld(retainedWorld, failureSnapshot)
        || retainedWorld.Components().Find(first, component)->values.StorageIdentity()
            != failureSnapshot.Components().Find(first, component)->values.StorageIdentity()) return false;
    return true;
}

int main()
{
    using namespace dillen;
    using namespace dillen::kernel;
    using namespace dillen::runtime;

    const EntityTypeId countryType = StableEntityTypeId(
        "dillen.entity.country"
    );
    const ComponentTypeId identityType = StableComponentTypeId(
        "dillen.component.identity"
    );
    ComponentSchema identitySchema;
    identitySchema.type = identityType;
    identitySchema.canonicalName = "dillen.component.identity";
    identitySchema.version = 1;
    MechanismFieldSchema tagField;
    tagField.name = "tag";
    tagField.kind = MechanismValueKind::String;
    tagField.required = true;
    identitySchema.fields.push_back(tagField);
    MechanismFieldSchema populationField;
    populationField.name = "population";
    populationField.kind = MechanismValueKind::Integer;
    populationField.defaultValue = MechanismValue(std::int64_t{0});
    identitySchema.fields.push_back(populationField);
    MechanismFieldSchema listField;
    listField.name = "payload_list";
    listField.kind = MechanismValueKind::List;
    listField.listElementKind = MechanismValueKind::Integer;
    listField.defaultValue = MechanismValue(MechanismValue::List{});
    identitySchema.fields.push_back(listField);
    MechanismFieldSchema objectField;
    objectField.name = "payload_object";
    objectField.kind = MechanismValueKind::Object;
    objectField.defaultValue = MechanismValue(MechanismValue::Object{});
    identitySchema.fields.push_back(objectField);

    ComponentSchemaRegistry componentSchemas;
    if (componentSchemas.Register(std::move(identitySchema))
        != ComponentSchemaRegisterResult::Added)
    {
        std::cerr << "Component Schema registration failed\n";
        return 1;
    }
    componentSchemas.Freeze();

    EntityDefinition firstCountry;
    firstCountry.type = countryType;
    firstCountry.canonicalName = "country.alpha";
    firstCountry.id = StableEntityDefinitionId(
        countryType,
        firstCountry.canonicalName
    );
    firstCountry.source.sourceName = "entity_world_slice_probe";
    firstCountry.components.push_back({identityType, 1, {
        {"tag", MechanismValue(std::string("AAA"))},
        {"population", MechanismValue(std::int64_t{100})}
    }});
    EntityDefinition secondCountry;
    secondCountry.type = countryType;
    secondCountry.canonicalName = "country.beta";
    secondCountry.id = StableEntityDefinitionId(
        countryType,
        secondCountry.canonicalName
    );
    secondCountry.source.sourceName = "entity_world_slice_probe";
    secondCountry.components.push_back({identityType, 1, {
        {"tag", MechanismValue(std::string("BBB"))}
    }});
    const EntityDefinitionId firstDefinition = firstCountry.id;
    const EntityDefinitionId secondDefinition = secondCountry.id;
    const EntityId firstEntity = StableEntityId(firstDefinition);
    const EntityId secondEntity = StableEntityId(secondDefinition);

    EntityDefinitionRegistry entityDefinitions;
    if (entityDefinitions.Declare(firstCountry, componentSchemas)
            != EntityDefinitionDeclareResult::Added
        || entityDefinitions.Declare(secondCountry, componentSchemas)
            != EntityDefinitionDeclareResult::Added)
    {
        std::cerr << "Entity Definition registration failed\n";
        return 2;
    }
    entityDefinitions.Freeze();

    const MechanismTypeId mechanismType = StableMechanismTypeId(
        "dillen.mechanism.policy"
    );
    MechanismSchema mechanismSchema;
    mechanismSchema.type = mechanismType;
    mechanismSchema.canonicalName = "dillen.mechanism.policy";
    mechanismSchema.version = 1;
    MechanismFieldSchema levelField;
    levelField.name = "level";
    levelField.kind = MechanismValueKind::Integer;
    levelField.defaultValue = MechanismValue(std::int64_t{1});
    mechanismSchema.fields.push_back(levelField);
    MechanismRoleSchema ownerRole;
    ownerRole.name = "owner";
    ownerRole.referenceKind = MechanismReferenceKind::Entity;
    ownerRole.referenceType = countryType.value;
    ownerRole.minimumCount = 1;
    ownerRole.maximumCount = 1;
    mechanismSchema.roles.push_back(ownerRole);
    MechanismSchemaRegistry mechanismSchemas;
    if (mechanismSchemas.Register(std::move(mechanismSchema))
        != MechanismSchemaRegisterResult::Added)
    {
        std::cerr << "Mechanism Schema registration failed\n";
        return 3;
    }
    mechanismSchemas.Freeze();
    AlgorithmRegistry algorithms;
    algorithms.Freeze();

    const auto makeDefinition = [mechanismType, countryType](
        std::string name,
        EntityId owner)
    {
        MechanismDefinition definition;
        definition.type = mechanismType;
        definition.canonicalName = std::move(name);
        definition.id = StableMechanismDefinitionId(
            mechanismType,
            definition.canonicalName
        );
        definition.schemaVersion = 1;
        definition.roles["owner"] = {{
            MechanismReferenceKind::Entity,
            countryType.value,
            owner.value
        }};
        definition.source.sourceName = "entity_world_slice_probe";
        return definition;
    };
    MechanismDefinition active = makeDefinition("active_policy", firstEntity);
    MechanismDefinition dormant = makeDefinition("dormant_policy", secondEntity);
    const MechanismDefinitionId activeDefinition = active.id;
    const MechanismDefinitionId dormantDefinition = dormant.id;
    MechanismDefinitionRegistry mechanismDefinitions;
    if (mechanismDefinitions.Declare(
            active,
            mechanismSchemas,
            algorithms) != MechanismDefinitionDeclareResult::Added
        || mechanismDefinitions.Declare(
            dormant,
            mechanismSchemas,
            algorithms) != MechanismDefinitionDeclareResult::Added)
    {
        std::cerr << "Mechanism Definition registration failed\n";
        return 4;
    }
    mechanismDefinitions.Freeze();

    MechanismSpawnDefinition spawn;
    spawn.canonicalName = "initial_active_policies";
    spawn.definition = activeDefinition;
    spawn.id = StableMechanismSpawnDefinitionId(
        spawn.definition,
        spawn.canonicalName
    );
    spawn.count = 2;
    spawn.initialFields["level"] = MechanismValue(std::int64_t{3});
    spawn.source.sourceName = "entity_world_slice_probe";
    MechanismSpawnDefinitionRegistry spawns;
    if (spawns.Declare(spawn, mechanismDefinitions, mechanismSchemas)
        != MechanismSpawnDeclareResult::Added)
    {
        std::cerr << "Mechanism Spawn registration failed\n";
        return 5;
    }
    spawns.Freeze();

    RulesetDefinition ruleset;
    ruleset.canonicalName = "dillen.test.entity_world";
    ruleset.id = StableRulesetId(ruleset.canonicalName);
    ruleset.version = 1;
    ruleset.requiredSchemas.push_back({mechanismType, 1});
    ruleset.requiredComponents.push_back({identityType, 1});
    ruleset.requiredDefinitions = {activeDefinition, dormantDefinition};
    ruleset.requiredEntityDefinitions = {
        firstDefinition,
        secondDefinition
    };
    ruleset.requiredMechanismSpawns = {spawn.id};
    PackageManifestRegistry manifests;
    manifests.Freeze();
    PackageLock packageLock;
    PackageLockReport lockReport;
    if (!PackageLockBuilder{}.Resolve(
            manifests,
            ruleset,
            packageLock,
            lockReport))
    {
        std::cerr << "Package Lock construction failed\n";
        return 6;
    }

    FrozenRuntimeCatalog catalog;
    RuntimeCompileReport compileReport;
    RuntimeCapabilityContractRegistry capabilityContracts;
    capabilityContracts.Freeze();
    if (!RuntimeCompiler{}.Compile(
            ruleset,
            packageLock,
            mechanismSchemas,
            componentSchemas,
            algorithms,
            mechanismDefinitions,
            entityDefinitions,
            spawns,
            capabilityContracts,
            catalog,
            compileReport))
    {
        std::cerr << "Runtime Catalog compilation failed\n";
        return 7;
    }

    world::AuthoritativeWorld authoritativeWorld;
    world::InitialWorldBuildReport worldReport;
    if (!world::InitialWorldBuilder{}.Build(
            catalog,
            authoritativeWorld,
            worldReport))
    {
        std::cerr << "Initial World construction failed\n";
        return 8;
    }
    const ComponentFieldSlotId populationSlot =
        *catalog.ResolveComponentFieldSlot(identityType, 1, "population");
    const MechanismFieldSlotId levelSlot =
        *catalog.ResolveDefinitionFieldSlot(activeDefinition, "level");
    const MechanismRoleSlotId ownerSlot =
        *catalog.ResolveRoleSlot(mechanismType, 1, "owner");
    const world::ComponentRecord* firstIdentity =
        authoritativeWorld.Components().Find(firstEntity, identityType);
    const world::ComponentRecord* secondIdentity =
        authoritativeWorld.Components().Find(secondEntity, identityType);
    if (authoritativeWorld.Entities().Size() != 2
        || authoritativeWorld.Components().Size() != 2
        || authoritativeWorld.Mechanisms().Size() != 2
        || authoritativeWorld.Mechanisms().FindByDefinition(
            activeDefinition).size() != 2
        || !authoritativeWorld.Mechanisms().FindByDefinition(
            dormantDefinition).empty()
        || firstIdentity == nullptr
        || secondIdentity == nullptr
        || firstIdentity->values[populationSlot.value]
            != MechanismValue(std::int64_t{100})
        || secondIdentity->values[populationSlot.value]
            != MechanismValue(std::int64_t{0}))
    {
        std::cerr << "Authoritative Entity/Component/Spawn state mismatch\n";
        return 9;
    }

    world::RelationIndex relations;
    const RelationTypeId allianceType = StableRelationTypeId(
        "dillen.relation.alliance"
    );
    RelationId relation;
    if (relations.Add(
            allianceType,
            firstEntity,
            secondEntity,
            authoritativeWorld.Entities(),
            relation) != world::RelationAddResult::Added
        || relations.Outgoing(allianceType, firstEntity).size() != 1
        || relations.Incoming(allianceType, secondEntity).size() != 1
        || relations.Find(relation) == nullptr)
    {
        std::cerr << "Relation Index mismatch\n";
        return 10;
    }

    world::AuthoritativeWorld transactionWorld;
    runtime::KernelRuntime runtime(transactionWorld, catalog);
    const MechanismInstanceId spawnedMechanism =
        StableMechanismInstanceId(activeDefinition, 0);
    const RngStreamId simulationRng = StableRngStreamId(
        "dillen.rng.simulation"
    );
    const AlgorithmEventTypeId lowPriorityEvent =
        StableAlgorithmEventTypeId("dillen.event.low_priority");
    const AlgorithmEventTypeId normalPriorityEvent =
        StableAlgorithmEventTypeId("dillen.event.normal_priority");
    const AlgorithmEventTypeId secondNormalPriorityEvent =
        StableAlgorithmEventTypeId("dillen.event.normal_priority_second");
    const AlgorithmEventTypeId highPriorityEvent =
        StableAlgorithmEventTypeId("dillen.event.high_priority");

    WorldTransaction initialTransaction;
    initialTransaction.commands = {
        WorldCommand::CreateEntity(firstDefinition),
        WorldCommand::CreateEntity(secondDefinition),
        WorldCommand::SetComponentField(
            firstEntity,
            identityType,
            populationSlot,
            MechanismValue(std::int64_t{150})
        ),
        WorldCommand::AddRelation(
            allianceType,
            firstEntity,
            secondEntity
        ),
        WorldCommand::SpawnMechanism(spawn.id),
        WorldCommand::CreateRngStream(simulationRng, 0xD111EULL),
        WorldCommand::AdvanceRngStream(simulationRng, 0, 2),
        WorldCommand::ScheduleEvent(
            highPriorityEvent,
            spawnedMechanism,
            2,
            10,
            MechanismValue(std::string("high"))
        ),
        WorldCommand::ScheduleEvent(
            lowPriorityEvent,
            spawnedMechanism,
            2,
            -10,
            MechanismValue(std::string("low"))
        ),
        WorldCommand::ScheduleEvent(
            normalPriorityEvent,
            spawnedMechanism,
            2,
            0,
            MechanismValue(std::string("normal"))
        ),
        WorldCommand::ScheduleEvent(
            secondNormalPriorityEvent,
            spawnedMechanism,
            2,
            0,
            MechanismValue(std::string("normal_second"))
        )
    };
    const WorldTransactionResult initialCommit =
        runtime.ApplyImmediate(initialTransaction, 0);
    const world::ComponentRecord* committedIdentity =
        transactionWorld.Components().Find(firstEntity, identityType);
    const DeterministicRngStream* committedRng =
        transactionWorld.RngStreams().Find(simulationRng);
    const auto& scheduledEvents =
        transactionWorld.AlgorithmEvents().Pending();
    if (!initialCommit
        || initialCommit.commandIndex != initialTransaction.commands.size()
        || transactionWorld.Entities().Size() != 2
        || transactionWorld.Components().Size() != 2
        || transactionWorld.Relations().Size() != 1
        || transactionWorld.Mechanisms().Find(spawnedMechanism) == nullptr
        || committedIdentity == nullptr
        || committedIdentity->values[populationSlot.value]
            != MechanismValue(std::int64_t{150})
        || committedRng == nullptr
        || committedRng->drawCount != 2
        || scheduledEvents.size() != 4
        || scheduledEvents[0].type != lowPriorityEvent
        || scheduledEvents[1].type != normalPriorityEvent
        || scheduledEvents[2].type != secondNormalPriorityEvent
        || scheduledEvents[1].sequence >= scheduledEvents[2].sequence
        || scheduledEvents[3].type != highPriorityEvent
        || transactionWorld.Revision() != 1
        || runtime.RngSnapshot().Preview(simulationRng, 0)
            != DeterministicRngValue(0xD111EULL, 2))
    {
        std::cerr << "Unified World transaction commit mismatch\n";
        return 11;
    }

    const runtime::WorldQuerySnapshotHandle committedSnapshot =
        runtime.AcquireQuerySnapshot();
    if (committedSnapshot == nullptr)
    {
        std::cerr << "World Query snapshot publication missing\n";
        return 12;
    }
    const MechanismValue* committedPopulation =
        committedSnapshot->Components().FindField(
            firstEntity,
            identityType,
            populationSlot
        );
    if (!committedSnapshot->IsPublished()
        || committedSnapshot->Tick() != transactionWorld.Tick()
        || committedSnapshot->Revision() != transactionWorld.Revision()
        || committedSnapshot->Mechanisms().Tick()
            != committedSnapshot->Tick()
        || committedSnapshot->Mechanisms().Revision()
            != committedSnapshot->Revision()
        || committedSnapshot->Entities().Find(firstEntity) == nullptr
        || committedSnapshot->Entities().FindByDefinition(
            firstDefinition).size() != 1
        || committedSnapshot->Entities().FindByType(countryType).size() != 2
        || committedSnapshot->Components().FindOwners(identityType).size()
            != 2
        || committedSnapshot->Components().FindTypes(firstEntity).size()
            != 1
        || committedPopulation == nullptr
        || *committedPopulation != MechanismValue(std::int64_t{150})
        || committedSnapshot->Relations().Find(relation) == nullptr
        || committedSnapshot->Relations().FindByType(allianceType).size()
            != 1
        || committedSnapshot->Relations().Outgoing(
            allianceType,
            firstEntity).size() != 1
        || committedSnapshot->Relations().Incoming(
            allianceType,
            secondEntity).size() != 1
        || committedSnapshot->Mechanisms().Find(spawnedMechanism) == nullptr
        || committedSnapshot->Mechanisms().FindField(
            spawnedMechanism,
            levelSlot) == nullptr
        || *committedSnapshot->Mechanisms().FindField(
            spawnedMechanism,
            levelSlot) != MechanismValue(std::int64_t{3})
        || committedSnapshot->Mechanisms().FindRole(
            spawnedMechanism,
            ownerSlot) == nullptr
        || committedSnapshot->Mechanisms().FindRole(
            spawnedMechanism,
            ownerSlot)->front().value != firstEntity.value
        || runtime.Query().Publication()
            != committedSnapshot->Publication())
    {
        std::cerr << "Consistent World Query snapshot mismatch\n";
        return 12;
    }

    const RelationId allianceId = StableRelationId(
        allianceType,
        firstEntity,
        secondEntity
    );
    WorldTransaction removeAndCancelTransaction;
    removeAndCancelTransaction.commands = {
        WorldCommand::RemoveRelation(allianceId),
        WorldCommand::AddRelation(
            allianceType,
            firstEntity,
            secondEntity
        ),
        WorldCommand::CancelEvent(4),
        WorldCommand::ScheduleEvent(
            secondNormalPriorityEvent,
            spawnedMechanism,
            2,
            0,
            MechanismValue(std::string("normal_second_rescheduled"))
        )
    };
    const WorldTransactionResult removeAndCancelCommit =
        runtime.ApplyImmediate(removeAndCancelTransaction, 0);
    const auto& rescheduledEvents =
        transactionWorld.AlgorithmEvents().Pending();
    if (!removeAndCancelCommit
        || transactionWorld.Relations().Find(allianceId) == nullptr
        || rescheduledEvents.size() != 4
        || rescheduledEvents[1].type != normalPriorityEvent
        || rescheduledEvents[2].type != secondNormalPriorityEvent
        || rescheduledEvents[1].sequence >= rescheduledEvents[2].sequence
        || transactionWorld.Revision() != 2)
    {
        std::cerr << "Relation removal or Event cancellation mismatch\n";
        return 13;
    }

    WorldTransaction rejectedTransaction;
    rejectedTransaction.commands = {
        WorldCommand::SetComponentField(
            firstEntity,
            identityType,
            populationSlot,
            MechanismValue(std::int64_t{200})
        ),
        WorldCommand::AddRelation(
            allianceType,
            firstEntity,
            secondEntity
        ),
        WorldCommand::AdvanceRngStream(simulationRng, 2, 1)
    };
    const WorldTransactionResult rejectedCommit =
        runtime.ApplyImmediate(rejectedTransaction, 0);
    const world::ComponentRecord* rolledBackIdentity =
        transactionWorld.Components().Find(firstEntity, identityType);
    if (rejectedCommit
        || rejectedCommit.status != WorldTransactionStatus::RelationRejected
        || rejectedCommit.commandIndex != 1
        || rolledBackIdentity == nullptr
        || rolledBackIdentity != committedIdentity
        || &transactionWorld.Components().All()
            != &committedSnapshot->Components().All()
        || rolledBackIdentity->values[populationSlot.value]
            != MechanismValue(std::int64_t{150})
        || transactionWorld.RngStreams().Find(simulationRng)->drawCount != 2
        || transactionWorld.Revision() != 2)
    {
        std::cerr << "Unified World transaction rollback mismatch\n";
        return 14;
    }

    WorldTransaction rngConflictTransaction;
    rngConflictTransaction.commands = {
        WorldCommand::SetComponentField(
            firstEntity,
            identityType,
            populationSlot,
            MechanismValue(std::int64_t{210})
        ),
        WorldCommand::AdvanceRngStream(simulationRng, 0, 1)
    };
    const WorldTransactionResult rngConflict =
        runtime.ApplyImmediate(rngConflictTransaction, 0);
    if (rngConflict
        || rngConflict.status != WorldTransactionStatus::RngRejected
        || rngConflict.commandIndex != 1
        || transactionWorld.Components().Find(
            firstEntity,
            identityType)->values[populationSlot.value]
            != MechanismValue(std::int64_t{150})
        || transactionWorld.RngStreams().Find(simulationRng)->drawCount != 2
        || transactionWorld.Revision() != 2)
    {
        std::cerr << "RNG optimistic transaction rollback mismatch\n";
        return 15;
    }

    const auto populationTransaction = [=](std::int64_t population)
    {
        WorldTransaction transaction;
        transaction.commands.push_back(WorldCommand::SetComponentField(
            firstEntity,
            identityType,
            populationSlot,
            MechanismValue(population)
        ));
        return transaction;
    };
    runtime.Enqueue(populationTransaction(110), 1, 10);
    runtime.Enqueue(populationTransaction(120), 1, -10);
    runtime.Enqueue(populationTransaction(130), 1, 0);
    runtime.Enqueue(populationTransaction(140), 1, 0);
    const MechanismSchedulerTickResult orderedTick = runtime.RunTick(1);
    const world::ComponentRecord* orderedIdentity =
        transactionWorld.Components().Find(firstEntity, identityType);
    if (!orderedTick
        || orderedTick.transactions.size() != 4
        || orderedTick.transactions[0].priority != -10
        || orderedTick.transactions[1].priority != 0
        || orderedTick.transactions[2].priority != 0
        || orderedTick.transactions[1].sequence
            >= orderedTick.transactions[2].sequence
        || orderedTick.transactions[3].priority != 10
        || orderedIdentity == nullptr
        || orderedIdentity->values[populationSlot.value]
            != MechanismValue(std::int64_t{110})
        || transactionWorld.AlgorithmEvents().Size() != 4)
    {
        std::cerr << "Stable World command ordering mismatch\n";
        return 16;
    }

    const runtime::WorldQuerySnapshotHandle orderedSnapshot =
        runtime.AcquireQuerySnapshot();
    if (orderedSnapshot == nullptr)
    {
        std::cerr << "Updated World Query snapshot publication missing\n";
        return 17;
    }
    const MechanismValue* frozenPopulation =
        committedSnapshot->Components().FindField(
            firstEntity,
            identityType,
            populationSlot
        );
    const MechanismValue* orderedPopulation =
        orderedSnapshot->Components().FindField(
            firstEntity,
            identityType,
            populationSlot
        );
    if (orderedSnapshot->Publication()
            <= committedSnapshot->Publication()
        || orderedSnapshot->Tick() != 1
        || orderedSnapshot->Revision() != transactionWorld.Revision()
        || frozenPopulation == nullptr
        || *frozenPopulation != MechanismValue(std::int64_t{150})
        || orderedPopulation == nullptr
        || *orderedPopulation != MechanismValue(std::int64_t{110})
        || orderedSnapshot->Components().Find(firstEntity, identityType)
                ->values.data()
            == committedSnapshot->Components().Find(firstEntity, identityType)
                ->values.data()
        || orderedSnapshot->Components().Find(secondEntity, identityType)
                ->values.data()
            != committedSnapshot->Components().Find(secondEntity, identityType)
                ->values.data())
    {
        std::cerr << "Stable World Query generation mismatch\n";
        return 17;
    }

    const std::uint64_t revisionBeforeInbox = transactionWorld.Revision();
    const MechanismSchedulerTickResult inboxTick = runtime.RunTick(2);
    if (!inboxTick
        || !transactionWorld.AlgorithmEvents().Empty()
        || transactionWorld.Revision() != revisionBeforeInbox + 1)
    {
        std::cerr << "Authoritative Algorithm Inbox mismatch\n";
        return 18;
    }

    // The Query Snapshots share the stores' copy-on-write payloads instead of
    // rebuilding their own secondary indexes, which is only sound while the
    // stores keep those indexes in the order the snapshots used to produce:
    // ascending id (kernel/sorted_id_index.hpp). A regression here silently
    // reorders every Query that iterates an index, and therefore the commands
    // it emits and the bytes they save to.
    //
    // This world holds only a couple of ids per index, so it is a breadth
    // check -- it covers all six index kinds, but is too small to be sure a
    // creation-order regression would land out of order. scale_probe asserts
    // the same property over 250 ids, where it cannot pass by luck.
    const auto ascending = [](const auto& ids)
    {
        for (std::size_t index = 1; index < ids.size(); ++index)
        {
            if (!(ids[index - 1] < ids[index]))
            {
                return false;
            }
        }
        return true;
    };
    const runtime::WorldQuerySnapshot& indexQuery = runtime.Query();
    const std::vector<EntityId>& storedByType =
        transactionWorld.Entities().FindByType(countryType);
    const std::vector<EntityId>& storedByDefinition =
        transactionWorld.Entities().FindByDefinition(firstDefinition);
    const std::vector<EntityId>& storedOwners =
        transactionWorld.Components().FindOwners(identityType);
    const std::vector<ComponentTypeId>& storedTypes =
        transactionWorld.Components().FindTypes(firstEntity);
    const std::vector<RelationId>& storedRelations =
        transactionWorld.Relations().FindByType(allianceType);
    const std::vector<MechanismInstanceId>& storedInstances =
        transactionWorld.Mechanisms().FindByType(mechanismType);
    if (storedByType.empty()
        || storedOwners.empty()
        || storedTypes.empty()
        || storedRelations.empty()
        || storedInstances.empty()
        || !ascending(storedByType)
        || !ascending(storedByDefinition)
        || !ascending(storedOwners)
        || !ascending(storedTypes)
        || !ascending(storedRelations)
        || !ascending(storedInstances)
        || !ascending(indexQuery.Entities().FindByType(countryType))
        || !ascending(indexQuery.Entities().FindByDefinition(firstDefinition))
        || !ascending(indexQuery.Components().FindOwners(identityType))
        || !ascending(indexQuery.Components().FindTypes(firstEntity))
        || !ascending(indexQuery.Relations().FindByType(allianceType))
        || !ascending(indexQuery.Mechanisms().FindByType(mechanismType)))
    {
        std::cerr << "Query Snapshot secondary index order mismatch\n";
        return 19;
    }

    if (!CheckDynamicEntityInstances(
            catalog, firstDefinition, countryType, identityType, populationSlot))
    {
        return 20;
    }

    if (!CheckComponentCopyOnWrite(authoritativeWorld, catalog,
            firstEntity, secondEntity, identityType, populationSlot))
    {
        return 21;
    }

    if (!CheckOrderedSharedMap())
    {
        std::cerr << "Ordered shared map path copying or balancing mismatch\n";
        return 22;
    }

    if (!CheckStoreMetadataSharing(authoritativeWorld, catalog,
            firstDefinition, secondDefinition, identityType, populationSlot))
    {
        std::cerr << "Store metadata sharing or snapshot rollback mismatch\n";
        return 23;
    }

    if (!CheckRelationMetadataSharing(catalog, firstDefinition))
    {
        std::cerr << "Relation path sharing, indexes or rollback mismatch\n";
        return 24;
    }

    if (!CheckMechanismMetadataSharing(authoritativeWorld, catalog,
            activeDefinition, dormantDefinition, spawn.id, levelSlot))
    {
        std::cerr << "Mechanism path sharing, ordinals or rollback mismatch\n";
        return 25;
    }

    if (!CheckStagedTransactions(catalog, firstDefinition, secondDefinition,
            identityType, spawn.id, activeDefinition, levelSlot))
    {
        std::cerr << "Staged transaction validation, rollback or full change retention mismatch\n";
        return 26;
    }

    if (!CheckWorldMemoryMeasurement(catalog, firstEntity, secondEntity,
            identityType, activeDefinition))
    {
        std::cerr << "Read-only world memory measurement or sharing classification mismatch\n";
        return 27;
    }

    if (!CheckCatalogSharedWorldValues())
    {
        std::cerr << "Catalog shared initial values, world lifetime or write isolation mismatch\n";
        return 28;
    }

    std::cout
        << "Entity/Component/Relation/Spawn/Transaction slice: passed ("
        << authoritativeWorld.Entities().Size()
        << " entities, "
        << authoritativeWorld.Mechanisms().Size()
        << " explicit mechanism instances)\n";
    return 0;
}
