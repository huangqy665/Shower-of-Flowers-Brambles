#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <optional>

namespace dillen::apps {

struct ProductionIcBudget
{
    using Units = std::int64_t;
    static constexpr int count = 6;
    static constexpr Units scale = 32768;
    static constexpr Units commandRadix = 66000;
    using Slots = std::array<Units, count>;
    inline static constexpr std::array<const char*, count> keys{
        "lend_lease_q15", "consumer_goods_q15", "production_q15", "supplies_q15", "reinforcement_q15", "upgrade_q15"};
    inline static constexpr std::array<const char*, count> titles{
        "DISTRIBUTE_LENDLEASE", "DISTRIBUTE_CONSUMER_GOODS", "DISTRIBUTE_PRODUCTION", "DISTRIBUTE_SUPPLY",
        "DISTRIBUTE_REINFORCE", "DISTRIBUTE_UPGRADE"};

    Slots shares{}, amounts{};
    Units total = 0, aidLimit = 0;
    int locks = 0;

    static int ScreenRow(int slot) { return count - 1 - slot; }
    static bool Valid(const Slots& values)
    {
        return std::all_of(values.begin(), values.end(), [](Units value) { return value >= 0 && value <= scale; })
            && Sum(values) <= scale;
    }
    static Units Sum(const Slots& values) { return std::accumulate(values.begin(), values.end(), Units{}); }
    static std::optional<Units> Milli(double value)
    {
        if (!std::isfinite(value) || value < 0 || value > 2147483647.0) return {};
        return std::llround(value * 1000.0);
    }
    static Units Pack(const Slots& values, int first, int pin = 0)
    { return values[first] + commandRadix * (values[first + 1] + commandRadix * (values[first + 2] + commandRadix * (first ? pin / 3 : pin % 3))); }
    bool Locked(int slot) const { return (locks & (1 << ScreenRow(slot))) != 0; }
    Units Ceiling(int slot) const { return slot == 0 ? aidLimit : total; }
    void Settle(int moving)
    {
        Units left = total - Sum(amounts);
        while (left)
        {
            std::array<int, count> free{};
            int available = 0;
            for (int slot = 0; slot < count; ++slot)
                if (slot != moving && !Locked(slot) && (left > 0 ? amounts[slot] < Ceiling(slot) : amounts[slot] > 0))
                    free[available++] = slot;
            if (!available) break;
            const Units part = left / available, step = left > 0 ? 1 : -1;
            const Units odd = std::abs(left % available);
            for (int index = 0; index < available; ++index)
            {
                const int slot = free[index];
                const auto before = amounts[slot];
                amounts[slot] = std::clamp(before + part + (index < odd ? step : 0), Units{}, Ceiling(slot));
                left -= amounts[slot] - before;
            }
        }
        if (left && moving >= 0) amounts[moving] = std::clamp(amounts[moving] + left, Units{}, Ceiling(moving));
    }
    bool Load(Units capacity, const Slots& source, int lockMask, Units limit)
    {
        if (capacity < 0 || capacity > 2147483647000LL || !Valid(source) || lockMask < 0 || lockMask >= (1 << count)
            || limit < 0 || limit > capacity) return false;
        total = capacity;
        shares = source;
        locks = lockMask;
        aidLimit = total;
        for (int slot = 0; slot < count; ++slot) amounts[slot] = shares[slot] * total / scale;
        Settle(-1);
        aidLimit = limit;
        if (!Locked(0) && amounts[0] - limit >= 5)
        { amounts[0] = limit; Settle(0); }
        return true;
    }
    bool Move(int slot, Units requested)
    {
        if (slot < 0 || slot >= count || !total || Locked(slot)) return false;
        const auto before = amounts;
        amounts[slot] = std::clamp(requested, Units{}, Ceiling(slot));
        Settle(slot);
        return before != amounts;
    }
    Slots Encode() const
    {
        if (!total) return shares;
        Slots encoded{};
        for (int slot = 0; slot < count; ++slot)
            encoded[slot] = Locked(slot) ? shares[slot] : amounts[slot] * scale / total;
        Units excess = Sum(encoded) - scale;
        for (int slot = 0; slot < count && excess > 0; ++slot)
        {
            if (Locked(slot)) continue;
            const Units cut = std::min(encoded[slot], excess);
            encoded[slot] -= cut;
            excess -= cut;
        }
        return encoded;
    }
};

}
