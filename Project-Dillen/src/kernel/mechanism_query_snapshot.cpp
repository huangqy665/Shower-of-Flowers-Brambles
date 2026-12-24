#include "mechanism_query_snapshot.hpp"

#include <utility>

#include "world_read_log.hpp"

namespace dillen::kernel {

void MechanismQuerySnapshot::Publish(
    const MechanismInstanceStore& store,
    std::uint64_t tick,
    std::uint64_t revision
)
{
    instances_ = store;
    tick_ = tick;
    revision_ = revision;
    published_ = true;
}

void MechanismQuerySnapshot::Clear()
{
    instances_.Clear();
    tick_ = 0;
    revision_ = 0;
    published_ = false;
}

bool MechanismQuerySnapshot::IsPublished() const noexcept
{
    return published_;
}

std::uint64_t MechanismQuerySnapshot::Tick() const noexcept
{
    if (auto* reads = ActiveWorldQueryReads()) reads->tick = true;
    return tick_;
}

std::uint64_t MechanismQuerySnapshot::Revision() const noexcept
{
    if (auto* reads = ActiveWorldQueryReads()) reads->revision = true;
    return revision_;
}

std::size_t MechanismQuerySnapshot::Size() const noexcept
{
    NoteWorldQueryRead({WorldAccessKind::MechanismCount});
    return instances_.Size();
}

const MechanismInstance* MechanismQuerySnapshot::Find(
    MechanismInstanceId id
) const
{
    NoteWorldRead(WorldAccessKind::Mechanism, id.value);
    return instances_.Find(id);
}

const MechanismValue* MechanismQuerySnapshot::FindField(
    MechanismInstanceId id,
    MechanismFieldSlotId field
) const
{
    NoteWorldQueryRead({WorldAccessKind::MechanismField, id.value, 0, field.value},
        {WorldAccessKind::Mechanism, id.value});
    const MechanismInstance* instance = instances_.Find(id);
    if (instance == nullptr || field.value >= instance->values.size())
    {
        return nullptr;
    }
    return &instance->values[field.value];
}

const std::vector<MechanismReference>* MechanismQuerySnapshot::FindRole(
    MechanismInstanceId id,
    MechanismRoleSlotId role
) const
{
    NoteWorldQueryRead({WorldAccessKind::MechanismRole, id.value, 0, role.value},
        {WorldAccessKind::Mechanism, id.value});
    const MechanismInstance* instance = instances_.Find(id);
    if (instance == nullptr || role.value >= instance->roles.size())
    {
        return nullptr;
    }
    return &instance->roles[role.value];
}

const std::vector<MechanismInstanceId>&
MechanismQuerySnapshot::FindByDefinition(
    MechanismDefinitionId definition
) const
{
    NoteWorldQueryRead({WorldAccessKind::MechanismDefinition, definition.value});
    return instances_.FindByDefinition(definition);
}

const std::vector<MechanismInstanceId>&
MechanismQuerySnapshot::FindByType(MechanismTypeId type) const
{
    NoteWorldQueryRead({WorldAccessKind::MechanismType, type.value});
    return instances_.FindByType(type);
}

const MechanismInstanceStore::InstanceMap&
MechanismQuerySnapshot::All() const noexcept
{
    NoteWorldQueryRead({WorldAccessKind::MechanismAll}, {WorldAccessKind::Everything});
    return instances_.All();
}

}
