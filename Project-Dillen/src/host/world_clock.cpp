#include "world_clock.hpp"

#include <limits>
#include <set>

namespace dillen::host {
namespace {

bool Reject(std::string& message, const std::string& reason)
{
    message = "world clock: " + reason;
    return false;
}

bool Add(std::uint64_t first, std::uint64_t second, std::uint64_t& result)
{
    if (second > std::numeric_limits<std::uint64_t>::max() - first) return false;
    result = first + second;
    return true;
}

bool YearLength(const FixedCalendar& calendar, std::uint64_t& days, std::string& message)
{
    days = 0;
    if (!calendar.unitsPerDay || !calendar.unitsPerTick || calendar.monthLengths.empty())
        return Reject(message, "calendar requires positive units and a nonempty month cycle");
    for (const auto length : calendar.monthLengths)
        if (!length || !Add(days, length, days)) return Reject(message, "invalid or overflowing month cycle");
    return true;
}

struct ClockState
{
    FixedCalendar calendar;
    kernel::StaticDefinitionId definition;
    kernel::ComponentFieldSlotId originUnitsSlot;
    kernel::ComponentFieldSlotId originTickSlot;
    kernel::ComponentFieldSlotId initializedSlot;
    std::uint64_t originUnits = 0;
    std::uint64_t originTick = 0;
    bool initialized = false;
};

bool Nonnegative(const kernel::MechanismValue* value, std::uint64_t& result)
{
    const auto* integer = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
    if (!integer || *integer < 0) return false;
    result = static_cast<std::uint64_t>(*integer);
    return true;
}

bool ReadState(const runtime::KernelRuntime& runtime, const WorldClockBinding& binding, ClockState& state, std::string& message)
{
    const auto& catalog = runtime.Catalog();
    const auto& query = runtime.Query();
    const std::set<std::string> fields{binding.calendarField, binding.originUnitsField, binding.originTickField, binding.initializedField};
    const std::set<std::string> calendarFields{binding.unitsPerDayField, binding.unitsPerTickField, binding.monthLengthsField};
    if (!binding.entity || !binding.component || !binding.schemaVersion || fields.size() != 4 || fields.count("")
        || calendarFields.size() != 3 || calendarFields.count(""))
        return Reject(message, "binding requires distinct explicit state and calendar fields");
    const auto referenceSlot = catalog.ResolveComponentFieldSlot(binding.component, binding.schemaVersion, binding.calendarField);
    const auto unitsSlot = catalog.ResolveComponentFieldSlot(binding.component, binding.schemaVersion, binding.originUnitsField);
    const auto tickSlot = catalog.ResolveComponentFieldSlot(binding.component, binding.schemaVersion, binding.originTickField);
    const auto initializedSlot = catalog.ResolveComponentFieldSlot(binding.component, binding.schemaVersion, binding.initializedField);
    if (!referenceSlot || !unitsSlot || !tickSlot || !initializedSlot)
        return Reject(message, "declared clock component fields are missing");
    const auto* record = query.Components().Find(binding.entity, binding.component);
    if (!record || record->schemaVersion != binding.schemaVersion)
        return Reject(message, "clock component instance or schema version does not match the binding");
    const auto* referenceValue = query.Components().FindField(binding.entity, binding.component, *referenceSlot);
    const auto* reference = referenceValue ? std::get_if<kernel::MechanismReference>(&referenceValue->data) : nullptr;
    if (!reference || reference->kind != kernel::MechanismReferenceKind::StaticDefinition)
        return Reject(message, "calendar must be a typed static Definition reference");
    state.definition = kernel::StaticDefinitionId{reference->value};
    const auto* definition = catalog.FindStaticDefinition(state.definition);
    if (!definition || definition->type.value != reference->type)
        return Reject(message, "calendar Definition reference does not resolve");
    const auto readDefinition = [&](const std::string& field) {
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(state.definition, field);
        return slot ? catalog.FindStaticDefinitionValue(state.definition, *slot) : nullptr;
    };
    const auto* lengthsValue = readDefinition(binding.monthLengthsField);
    const auto* lengths = lengthsValue ? std::get_if<kernel::MechanismValue::List>(&lengthsValue->data) : nullptr;
    if (!Nonnegative(readDefinition(binding.unitsPerDayField), state.calendar.unitsPerDay)
        || !Nonnegative(readDefinition(binding.unitsPerTickField), state.calendar.unitsPerTick) || !lengths)
        return Reject(message, "calendar fields require integer units and a List of integer month lengths");
    for (const auto& value : *lengths)
    {
        std::uint64_t length = 0;
        if (!Nonnegative(&value, length)) return Reject(message, "month length must be an integer");
        state.calendar.monthLengths.push_back(length);
    }
    std::uint64_t days = 0;
    if (!YearLength(state.calendar, days, message)) return false;
    const auto* initializedValue = query.Components().FindField(binding.entity, binding.component, *initializedSlot);
    const auto* initialized = initializedValue ? std::get_if<bool>(&initializedValue->data) : nullptr;
    if (!initialized || !Nonnegative(query.Components().FindField(binding.entity, binding.component, *unitsSlot), state.originUnits)
        || !Nonnegative(query.Components().FindField(binding.entity, binding.component, *tickSlot), state.originTick))
        return Reject(message, "clock anchor fields are absent, negative or incorrectly typed");
    state.originUnitsSlot = *unitsSlot;
    state.originTickSlot = *tickSlot;
    state.initializedSlot = *initializedSlot;
    state.initialized = *initialized;
    return true;
}

bool AtTick(const ClockState& state, std::uint64_t tick, CalendarDate& date, std::string& message)
{
    if (!state.initialized || tick < state.originTick) return Reject(message, "uninitialized anchor or tick precedes anchor");
    std::uint64_t units = 0;
    return state.calendar.AtTick(state.originUnits, state.originTick, tick, units, date, message);
}

}


bool InitializeWorldClock(runtime::KernelRuntime& runtime, const WorldClockConfiguration& configuration, std::string& message)
{
    message.clear();
    ClockState state;
    if (!ReadState(runtime, configuration.binding, state, message)) return false;
    if (state.initialized) return Reject(message, "clock anchor is already initialized");
    std::uint64_t units = 0;
    if (!state.calendar.Encode(configuration.initialDate, units, message)) return false;
    const auto tick = runtime.Query().Tick();
    const auto maximum = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    if (units > maximum || tick > maximum) return Reject(message, "clock anchor exceeds the declared Integer range");
    const auto& binding = configuration.binding;
    kernel::WorldTransaction transaction;
    transaction.commands = {
        kernel::WorldCommand::SetComponentField(binding.entity, binding.component, state.originUnitsSlot, kernel::MechanismValue(static_cast<std::int64_t>(units))),
        kernel::WorldCommand::SetComponentField(binding.entity, binding.component, state.originTickSlot, kernel::MechanismValue(static_cast<std::int64_t>(tick))),
        kernel::WorldCommand::SetComponentField(binding.entity, binding.component, state.initializedSlot, kernel::MechanismValue(true))
    };
    return runtime.ApplyImmediate(transaction, tick) ? true : Reject(message, "anchor initialization transaction rejected");
}

bool ReadWorldClock(const runtime::KernelRuntime& runtime, const WorldClockBinding& binding, WorldClockReading& reading, std::string& message)
{
    message.clear();
    ClockState state;
    WorldClockReading candidate;
    if (!ReadState(runtime, binding, state, message)) return false;
    candidate.tick = runtime.Query().Tick();
    candidate.calendar = state.definition;
    if (!AtTick(state, candidate.tick, candidate.date, message)) return false;
    reading = candidate;
    return true;
}

bool AdvanceWorldClock(runtime::KernelRuntime& runtime, const WorldClockBinding& binding,
    std::uint64_t count, std::uint64_t& completed, std::string& message)
{
    message.clear();
    completed = 0;
    ClockState state;
    std::uint64_t target = 0;
    CalendarDate date;
    if (!ReadState(runtime, binding, state, message)) return false;
    if (!count || !Add(runtime.Query().Tick(), count, target)) return Reject(message, "invalid or overflowing step count");
    if (!AtTick(state, runtime.Query().Tick(), date, message) || !AtTick(state, target, date, message)) return false;
    while (completed < count)
    {
        if (!runtime.RunTick(runtime.Query().Tick() + 1)) return Reject(message, "runtime rejected the next tick");
        ++completed;
        WorldClockReading reading;
        if (!ReadWorldClock(runtime, binding, reading, message)) return false;
    }
    return true;
}

}
