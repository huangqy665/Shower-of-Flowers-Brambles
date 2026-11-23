#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "kernel_runtime.hpp"
#include "fixed_calendar.hpp"

namespace dillen::host {

using CalendarDate = kernel::CalendarDate;
using FixedCalendar = kernel::FixedCalendar;

struct WorldClockBinding
{
    kernel::EntityId entity;
    kernel::ComponentTypeId component;
    std::uint32_t schemaVersion = 1;
    std::string calendarField;
    std::string originUnitsField;
    std::string originTickField;
    std::string initializedField;
    std::string unitsPerDayField;
    std::string unitsPerTickField;
    std::string monthLengthsField;
};

struct WorldClockConfiguration
{
    WorldClockBinding binding;
    CalendarDate initialDate;
};

struct WorldClockReading
{
    CalendarDate date;
    kernel::StaticDefinitionId calendar;
    std::uint64_t tick = 0;
};

bool InitializeWorldClock(runtime::KernelRuntime& runtime, const WorldClockConfiguration& configuration, std::string& message);
bool ReadWorldClock(const runtime::KernelRuntime& runtime, const WorldClockBinding& binding,
    WorldClockReading& reading, std::string& message);
bool AdvanceWorldClock(runtime::KernelRuntime& runtime, const WorldClockBinding& binding,
    std::uint64_t count, std::uint64_t& completed, std::string& message);

}
