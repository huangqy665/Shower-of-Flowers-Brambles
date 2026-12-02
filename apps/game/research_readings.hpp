#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include "../native_world_session.hpp"
#include "research_leadership.hpp"

namespace dillen::apps::research {

using Value = kernel::MechanismValue;
template<class Type> inline const Type* As(const Value* value)
{ return value ? std::get_if<Type>(&value->data) : nullptr; }

template<class Map> inline const Value* Get(const Map& values, const std::string& key)
{
    const auto found = values.find(key);
    return found == values.end() ? nullptr : &found->second;
}
inline const Value* Member(const Value* value, const std::string& key)
{
    const auto* object = As<Value::Object>(value);
    return object ? Get(*object, key) : nullptr;
}
inline std::optional<double> Number(const Value* value)
{
    if (const auto* number = As<double>(value); number && std::isfinite(*number)) return *number;
    if (const auto* integer = As<std::int64_t>(value)) return static_cast<double>(*integer);
    return {};
}

struct Clock
{
    kernel::FixedCalendar calendar;
    kernel::CalendarDate date;
    std::optional<std::uint64_t> now;

    template<class Read> void ReadFrom(const host::StandaloneSession& session, std::uint64_t tick, Read read)
    {
        *this = {};
        const auto binding = NativeWorldClockBinding();
        const auto* initialized = As<bool>(read(binding.entity, binding.initializedField.c_str()));
        const auto* units = As<std::int64_t>(read(binding.entity, binding.originUnitsField.c_str()));
        const auto* anchor = As<std::int64_t>(read(binding.entity, binding.originTickField.c_str()));
        const auto* ref = As<kernel::MechanismReference>(read(binding.entity, binding.calendarField.c_str()));
        const auto* def = ref ? session.StaticDefinitions().Resolve(*ref) : nullptr;
        if (!initialized || !*initialized || !units || *units < 0 || !anchor || *anchor < 0 || !def) return;
        const auto* day = As<std::int64_t>(Get(def->fields, binding.unitsPerDayField));
        const auto* step = As<std::int64_t>(Get(def->fields, binding.unitsPerTickField));
        const auto* months = As<Value::List>(Get(def->fields, binding.monthLengthsField));
        if (!day || *day <= 0 || !step || *step <= 0 || !months) return;
        calendar.unitsPerDay = *day;
        calendar.unitsPerTick = *step;
        for (const auto& month : *months)
        {
            const auto* length = As<std::int64_t>(&month);
            if (!length || *length <= 0) return;
            calendar.monthLengths.push_back(*length);
        }
        std::uint64_t current;
        std::string issue;
        if (calendar.AtTick(*units, *anchor, tick, current, date, issue)) now = current;
    }

    std::optional<std::int64_t> Gross(const Value* receipt) const
    {
        const auto* day = As<std::int64_t>(Member(receipt, "day"));
        const auto* status = As<std::string>(Member(receipt, "gross_status"));
        const auto* gross = As<std::int64_t>(Member(receipt, "gross_milli"));
        if (now && day && *day >= 0 && static_cast<std::uint64_t>(*day) == *now / calendar.unitsPerDay
            && status && *status == "complete" && gross && ResearchLeadershipDrag::ValidGross(*gross)) return *gross;
        return {};
    }

    template<class Local> std::string Finish(double days, Local local) const
    {
        static constexpr std::array months{"January","February","March","April","May","June",
            "July","August","September","October","November","December"};
        if (!now || !std::isfinite(days) || days < 0 || days >= static_cast<double>(
            (std::numeric_limits<std::uint64_t>::max() - *now) / calendar.unitsPerDay)) return {};
        kernel::CalendarDate finish;
        std::string issue;
        if (!calendar.Decode(*now + static_cast<std::uint64_t>(days) * calendar.unitsPerDay, finish, issue)
            || finish.month < 1 || finish.month > months.size()) return {};
        const auto month = local(months[finish.month - 1]);
        return month.empty() ? std::string{} : std::to_string(finish.year) + " " + month + " " + std::to_string(finish.day);
    }
};

inline std::string QueueLevel(int next)
{
    if (next < 1 || next >= 4000) return {};
    static constexpr std::pair<int, const char*> roman[]{{1000,"M"},{900,"CM"},{500,"D"},{400,"CD"},
        {100,"C"},{90,"XC"},{50,"L"},{40,"XL"},{10,"X"},{9,"IX"},{5,"V"},{4,"IV"},{1,"I"}};
    std::string text;
    for (const auto& [value, glyph] : roman)
        while (next >= value) { text += glyph; next -= value; }
    return text;
}

}
