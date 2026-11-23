#pragma once
#include <cstdint>
#include <limits>
#include <string>
#include <vector>
namespace dillen::kernel {
struct CalendarDate
{
    std::uint64_t year = 0;
    std::uint64_t month = 0;
    std::uint64_t day = 0;
    std::uint64_t unit = 0;
};
struct FixedCalendar
{
    std::uint64_t unitsPerDay = 0;
    std::uint64_t unitsPerTick = 0;
    std::vector<std::uint64_t> monthLengths;
    bool Encode(CalendarDate date, std::uint64_t& units, std::string& message) const;
    bool Decode(std::uint64_t units, CalendarDate& date, std::string& message) const;
    bool AtTick(std::uint64_t originUnits, std::uint64_t originTick, std::uint64_t tick,
        std::uint64_t& units, CalendarDate& date, std::string& message) const
    {
        if (tick < originTick || !Multiply(tick - originTick, unitsPerTick, units)
            || !Add(originUnits, units, units)) return Reject(message, "invalid anchor or date arithmetic overflow");
        return Decode(units, date, message);
    }
private:
    static bool Reject(std::string& message, const std::string& reason)
    {
        message = "calendar: " + reason;
        return false;
    }
    static bool Add(std::uint64_t first, std::uint64_t second, std::uint64_t& result)
    {
        if (second > std::numeric_limits<std::uint64_t>::max() - first) return false;
        result = first + second;
        return true;
    }
    static bool Multiply(std::uint64_t first, std::uint64_t second, std::uint64_t& result)
    {
        if (first && second > std::numeric_limits<std::uint64_t>::max() / first) return false;
        result = first * second;
        return true;
    }
    static bool YearLength(const FixedCalendar& calendar, std::uint64_t& days, std::string& message)
    {
        days = 0;
        if (!calendar.unitsPerDay || !calendar.unitsPerTick || calendar.monthLengths.empty())
            return Reject(message, "calendar requires positive units and a nonempty month cycle");
        for (const auto length : calendar.monthLengths)
            if (!length || !Add(days, length, days)) return Reject(message, "invalid or overflowing month cycle");
        return true;
    }
};
inline bool FixedCalendar::Encode(CalendarDate date, std::uint64_t& units, std::string& message) const
{
    message.clear();
    std::uint64_t daysPerYear = 0;
    if (!YearLength(*this, daysPerYear, message)) return false;
    if (!date.year || !date.month || date.month > monthLengths.size() || !date.day
        || date.day > monthLengths[static_cast<std::size_t>(date.month - 1)] || date.unit >= unitsPerDay)
        return Reject(message, "date is outside the declared calendar");
    std::uint64_t days = 0;
    if (!Multiply(date.year - 1, daysPerYear, days)) return Reject(message, "date arithmetic overflow");
    for (std::size_t month = 0; month < date.month - 1; ++month)
        if (!Add(days, monthLengths[month], days)) return Reject(message, "date arithmetic overflow");
    if (!Add(days, date.day - 1, days) || !Multiply(days, unitsPerDay, days) || !Add(days, date.unit, days))
        return Reject(message, "date arithmetic overflow");
    units = days;
    return true;
}

inline bool FixedCalendar::Decode(std::uint64_t units, CalendarDate& date, std::string& message) const
{
    message.clear();
    std::uint64_t daysPerYear = 0;
    if (!YearLength(*this, daysPerYear, message)) return false;
    const auto days = units / unitsPerDay;
    CalendarDate candidate;
    if (!Add(days / daysPerYear, 1, candidate.year)) return Reject(message, "year arithmetic overflow");
    auto remaining = days % daysPerYear;
    candidate.month = 1;
    for (const auto length : monthLengths)
    {
        if (remaining < length) break;
        remaining -= length;
        ++candidate.month;
    }
    candidate.day = remaining + 1;
    candidate.unit = units % unitsPerDay;
    date = candidate;
    return true;
}


}
